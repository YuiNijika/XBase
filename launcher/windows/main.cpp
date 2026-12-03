#include <windows.h>

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <filesystem>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <kasumi/commands/ksm_filesystem.h>
#include <kasumi/platform/ksm_window_frame.h>
#include <kasumi/platform/ksm_webview2_host.h>
#include <kasumi/platform/ksm_win32_resource_provider.h>

#include "app_plugins.h"

#if !defined(KASUMI_EXTERNAL_WEB) && !defined(KASUMI_DEV_MODE)
#include "web_resources.h"
#endif

namespace {

constexpr wchar_t kWindowTitle[] = L"XBase Launcher";
constexpr ULONG_PTR kDeepLinkCopyData = 0x58424153;
constexpr int kApplicationIconResource = 101;
constexpr UINT_PTR kSmokeTestTimer = 0x4B53;
constexpr UINT kSmokeTestTimeoutMs = 15000;
KSMWebView2Host *active_host = nullptr;

std::wstring WindowClassFor(bool dev_mode) {
  return dev_mode ? L"KasumiApplicationWindow.Dev"
                  : L"KasumiApplicationWindow";
}

std::wstring InstanceMutexFor(bool dev_mode) {
  return dev_mode ? L"Local\\XBaseLauncher.SingleInstance.Dev"
                  : L"Local\\XBaseLauncher.SingleInstance";
}
#if defined(KASUMI_WINDOW_DECORATIONS)
constexpr bool kWindowDecorations = KASUMI_WINDOW_DECORATIONS != 0;
#else
constexpr bool kWindowDecorations = true;
#endif
#if defined(KASUMI_WINDOW_RESIZABLE)
constexpr bool kWindowResizable = KASUMI_WINDOW_RESIZABLE != 0;
#else
constexpr bool kWindowResizable = true;
#endif

std::wstring ToWide(const std::string &value) {
  if (value.empty()) {
    return {};
  }
  const int size =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                          static_cast<int>(value.size()), nullptr, 0);
  if (size <= 0) {
    return {};
  }
  std::wstring result(static_cast<std::size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                      static_cast<int>(value.size()), result.data(), size);
  return result;
}

std::string ToUtf8(const std::wstring &value) {
  if (value.empty()) {
    return {};
  }
  const int size =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                          static_cast<int>(value.size()), nullptr, 0,
                          nullptr, nullptr);
  if (size <= 0) {
    return {};
  }
  std::string result(static_cast<std::size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                      static_cast<int>(value.size()), result.data(), size,
                      nullptr, nullptr);
  return result;
}

std::filesystem::path ExecutableDirectory() {
  wchar_t buffer[MAX_PATH]{};
  const DWORD length = GetModuleFileNameW(
      nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
  if (length == 0 || length == std::size(buffer)) {
    return std::filesystem::current_path();
  }
  return std::filesystem::path(buffer).parent_path();
}

std::wstring ExecutablePath() {
  wchar_t buffer[MAX_PATH]{};
  const DWORD length = GetModuleFileNameW(
      nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
  if (length == 0 || length == std::size(buffer)) {
    return {};
  }
  return std::wstring(buffer, length);
}

HICON LoadApplicationIcon(HINSTANCE instance, int width, int height) {
  const HICON icon = static_cast<HICON>(
      LoadImageW(instance, MAKEINTRESOURCEW(kApplicationIconResource),
                 IMAGE_ICON, width, height, LR_DEFAULTCOLOR | LR_SHARED));
  return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

std::optional<std::filesystem::path> LocalDataDirectory() {
  PWSTR known_folder = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE,
                                  nullptr, &known_folder)) ||
      known_folder == nullptr) {
    return std::nullopt;
  }
  std::filesystem::path result(known_folder);
  CoTaskMemFree(known_folder);
  return result / L"Kasumi" / ToWide(KASUMI_APP_PACKAGE_NAME);
}

std::optional<std::wstring> CommandLineValue(const std::wstring &flag) {
  int argument_count = 0;
  LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
  if (!arguments) {
    return std::nullopt;
  }
  std::optional<std::wstring> value;
  for (int index = 1; index < argument_count; ++index) {
    const std::wstring argument = arguments[index];
    if (argument == flag) {
      if (index + 1 < argument_count) {
        value = arguments[index + 1];
      }
      break;
    }
    if (argument.starts_with(flag + L"=")) {
      value = argument.substr(flag.size() + 1);
      break;
    }
  }
  LocalFree(arguments);
  return value;
}

bool HasCommandLineFlag(const wchar_t *flag) {
  int argument_count = 0;
  LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
  if (!arguments) {
    return false;
  }
  bool found = false;
  for (int index = 1; index < argument_count; ++index) {
    if (std::wstring(arguments[index]) == flag) {
      found = true;
      break;
    }
  }
  LocalFree(arguments);
  return found;
}

std::optional<std::wstring> DeepLinkArgument() {
  int argument_count = 0;
  LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
  if (!arguments) {
    return std::nullopt;
  }
  std::optional<std::wstring> value;
  for (int index = 1; index < argument_count; ++index) {
    const std::wstring argument = arguments[index];
    if (argument.size() >= 8 &&
        _wcsnicmp(argument.c_str(), L"xbase://", 8) == 0) {
      value = argument;
      break;
    }
  }
  LocalFree(arguments);
  return value;
}

bool WriteRegistryString(HKEY root, const wchar_t *subkey,
                         const wchar_t *name,
                         const std::wstring &value) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                      nullptr) != ERROR_SUCCESS) {
    return false;
  }
  const DWORD bytes =
      static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
  const LSTATUS status =
      RegSetValueExW(key, name, 0, REG_SZ,
                     reinterpret_cast<const BYTE *>(value.c_str()), bytes);
  RegCloseKey(key);
  return status == ERROR_SUCCESS;
}

void RegisterDeepLinkProtocol(bool dev_mode) {
  const std::wstring executable = ExecutablePath();
  if (executable.empty()) {
    return;
  }
  const std::wstring command = dev_mode
      ? L"\"" + executable + L"\" --dev \"%1\""
      : L"\"" + executable + L"\" \"%1\"";
  const std::wstring icon = L"\"" + executable + L"\",0";
  WriteRegistryString(HKEY_CURRENT_USER, L"Software\\Classes\\xbase",
                      nullptr, L"URL:XBase OAuth");
  WriteRegistryString(HKEY_CURRENT_USER, L"Software\\Classes\\xbase",
                      L"URL Protocol", L"");
  WriteRegistryString(HKEY_CURRENT_USER,
                      L"Software\\Classes\\xbase\\DefaultIcon", nullptr,
                      icon);
  WriteRegistryString(HKEY_CURRENT_USER,
                      L"Software\\Classes\\xbase\\shell\\open\\command",
                      nullptr, command);
}

bool ForwardDeepLink(HWND target, const std::wstring &url) {
  if (!target || url.empty()) {
    return false;
  }
  COPYDATASTRUCT data{};
  data.dwData = kDeepLinkCopyData;
  data.cbData =
      static_cast<DWORD>((url.size() + 1) * sizeof(wchar_t));
  data.lpData = const_cast<wchar_t *>(url.c_str());
  return SendMessageW(target, WM_COPYDATA, 0,
                      reinterpret_cast<LPARAM>(&data)) != 0;
}

void FocusPrimaryWindow(const std::wstring &window_class) {
  const HWND target = FindWindowW(window_class.c_str(), kWindowTitle);
  if (!target) {
    return;
  }
  if (IsIconic(target)) {
    ShowWindow(target, SW_RESTORE);
  }
  SetForegroundWindow(target);
}

std::vector<std::string> ConfiguredValues(const std::string &configured) {
  std::vector<std::string> values;
  std::size_t start = 0;
  while (start < configured.size()) {
    const std::size_t separator = configured.find(',', start);
    const std::size_t end =
        separator == std::string::npos ? configured.size() : separator;
    if (end > start) {
      values.push_back(configured.substr(start, end - start));
    }
    if (separator == std::string::npos) {
      break;
    }
    start = separator + 1;
  }
  return values;
}

std::vector<std::string> ConfiguredCommands() {
  return ConfiguredValues(KASUMI_APP_COMMANDS);
}

std::vector<std::string> ConfiguredPermissions() {
  return ConfiguredValues(KASUMI_APP_PERMISSIONS);
}

std::vector<std::string> ConfiguredFrameworkPlugins() {
  return ConfiguredValues(KASUMI_FRAMEWORK_PLUGINS);
}

std::vector<std::string> ConfiguredAppPlugins() {
  return ConfiguredValues(KASUMI_APP_PLUGINS);
}

std::vector<std::string> ConfiguredShellOrigins() {
  return ConfiguredValues(KASUMI_SHELL_ALLOWED_ORIGINS);
}

std::vector<std::string> ConfiguredHttpOrigins() {
  return ConfiguredValues(KASUMI_HTTP_ALLOWED_ORIGINS);
}

std::string ConfiguredWindowBackgroundColor() {
#if defined(KASUMI_WINDOW_BACKGROUND_COLOR)
  return "#" KASUMI_WINDOW_BACKGROUND_COLOR;
#else
  return {};
#endif
}

KSMWebView2ErrorPageOptions ConfiguredErrorPageOptions() {
  KSMWebView2ErrorPageOptions options;
#if defined(KASUMI_ERROR_PAGE_BACKGROUND_COLOR)
  options.background_color = "#" KASUMI_ERROR_PAGE_BACKGROUND_COLOR;
#endif
#if defined(KASUMI_ERROR_PAGE_CARD_COLOR)
  options.card_color = "#" KASUMI_ERROR_PAGE_CARD_COLOR;
#endif
#if defined(KASUMI_ERROR_PAGE_BORDER_COLOR)
  options.border_color = "#" KASUMI_ERROR_PAGE_BORDER_COLOR;
#endif
#if defined(KASUMI_ERROR_PAGE_TEXT_COLOR)
  options.text_color = "#" KASUMI_ERROR_PAGE_TEXT_COLOR;
#endif
#if defined(KASUMI_ERROR_PAGE_MUTED_TEXT_COLOR)
  options.muted_text_color = "#" KASUMI_ERROR_PAGE_MUTED_TEXT_COLOR;
#endif
#if defined(KASUMI_ERROR_PAGE_ACCENT_COLOR)
  options.accent_color = "#" KASUMI_ERROR_PAGE_ACCENT_COLOR;
#endif
#if defined(KASUMI_ERROR_PAGE_ERROR_COLOR)
  options.error_color = "#" KASUMI_ERROR_PAGE_ERROR_COLOR;
#endif
#if defined(KASUMI_ERROR_PAGE_TITLE)
  options.title = KASUMI_ERROR_PAGE_TITLE;
#endif
#if defined(KASUMI_ERROR_PAGE_HINT)
  options.hint = KASUMI_ERROR_PAGE_HINT;
#endif
  return options;
}

int ConfiguredWindowWidth() {
#if defined(KASUMI_WINDOW_WIDTH)
  return KASUMI_WINDOW_WIDTH > 0 ? KASUMI_WINDOW_WIDTH : 1080;
#else
  return 1080;
#endif
}

int ConfiguredWindowHeight() {
#if defined(KASUMI_WINDOW_HEIGHT)
  return KASUMI_WINDOW_HEIGHT > 0 ? KASUMI_WINDOW_HEIGHT : 720;
#else
  return 720;
#endif
}

int ConfiguredWindowMinWidth() {
#if defined(KASUMI_WINDOW_MIN_WIDTH)
  return KASUMI_WINDOW_MIN_WIDTH > 0 ? KASUMI_WINDOW_MIN_WIDTH : 320;
#else
  return 320;
#endif
}

int ConfiguredWindowMinHeight() {
#if defined(KASUMI_WINDOW_MIN_HEIGHT)
  return KASUMI_WINDOW_MIN_HEIGHT > 0 ? KASUMI_WINDOW_MIN_HEIGHT : 240;
#else
  return 240;
#endif
}

int ConfiguredWindowMaxWidth() {
#if defined(KASUMI_WINDOW_MAX_WIDTH)
  return KASUMI_WINDOW_MAX_WIDTH;
#else
  return 0;
#endif
}

int ConfiguredWindowMaxHeight() {
#if defined(KASUMI_WINDOW_MAX_HEIGHT)
  return KASUMI_WINDOW_MAX_HEIGHT;
#else
  return 0;
#endif
}

void ShowRuntimePrompt(HWND owner) {
  MessageBoxW(owner,
              L"XBase Launcher needs the Microsoft Edge WebView2 Evergreen "
              L"Runtime.\n\n"
              L"Install it from "
              L"https://developer.microsoft.com/microsoft-edge/webview2/ "
              L"and start the application again.",
              L"WebView2 Runtime Required", MB_OK | MB_ICONWARNING);
}

void WriteSelfTestError(const std::string& error) {
  wchar_t directory[MAX_PATH]{};
  const DWORD length =
      GetTempPathW(static_cast<DWORD>(std::size(directory)), directory);
  if (length == 0 || length >= std::size(directory)) {
    return;
  }
  const std::wstring path =
      std::wstring(directory) + L"xbase-self-test-error.txt";
  HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD written = 0;
  WriteFile(handle, error.data(), static_cast<DWORD>(error.size()), &written,
            nullptr);
  CloseHandle(handle);
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam,
                            LPARAM lparam) {
  switch (message) {
  case WM_ERASEBKGND:
    return 1;
  case WM_CLOSE:
    DestroyWindow(window);
    return 0;
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  case WM_COPYDATA: {
    const auto *data = reinterpret_cast<const COPYDATASTRUCT *>(lparam);
    if (data && data->dwData == kDeepLinkCopyData && data->lpData &&
        data->cbData >= sizeof(wchar_t)) {
      const std::size_t length = data->cbData / sizeof(wchar_t);
      std::wstring url(static_cast<const wchar_t *>(data->lpData), length);
      while (!url.empty() && url.back() == L'\0') {
        url.pop_back();
      }
      if (active_host && !url.empty()) {
        active_host->PushDeepLink(ToUtf8(url));
        return TRUE;
      }
      // The primary window exists but the host is not ready yet. Report
      // failure so the forwarding instance keeps retrying instead of
      // dropping the authorization callback.
      return FALSE;
    }
    return TRUE;
  }
  case WM_TIMER:
    if (wparam == kSmokeTestTimer) {
      PostQuitMessage(1);
      return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
  default:
    return DefWindowProcW(window, message, wparam, lparam);
  }
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
  const bool smoke_test = HasCommandLineFlag(L"--smoke-test");
  const bool dev_mode = HasCommandLineFlag(L"--dev");
  const std::wstring window_class_name = WindowClassFor(dev_mode);
  const std::wstring instance_mutex_name = InstanceMutexFor(dev_mode);
  const auto requested_url = CommandLineValue(L"--url");
  const std::wstring start_url =
      requested_url.value_or(L"https://app.local/index.html");
  const auto deep_link = DeepLinkArgument();
  SetLastError(ERROR_SUCCESS);
  HANDLE instance_mutex =
      CreateMutexW(nullptr, FALSE, instance_mutex_name.c_str());
  const bool dev_restart = dev_mode && !deep_link;
  if (!dev_restart && instance_mutex &&
      GetLastError() == ERROR_ALREADY_EXISTS) {
    if (deep_link) {
      for (int attempt = 0; attempt < 60; ++attempt) {
        const HWND target =
            FindWindowW(window_class_name.c_str(), kWindowTitle);
        if (target && ForwardDeepLink(target, *deep_link)) {
          FocusPrimaryWindow(window_class_name);
          CloseHandle(instance_mutex);
          return 0;
        }
        Sleep(50);
      }
    } else {
      for (int attempt = 0; attempt < 40; ++attempt) {
        if (FindWindowW(window_class_name.c_str(), kWindowTitle)) {
          FocusPrimaryWindow(window_class_name);
          CloseHandle(instance_mutex);
          return 0;
        }
        Sleep(50);
      }
    }
    CloseHandle(instance_mutex);
    return 0;
  }
  if (!smoke_test) {
    RegisterDeepLinkProtocol(dev_mode);
  }
  const HRESULT com_result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(com_result) && com_result != RPC_E_CHANGED_MODE) {
    return 1;
  }

  if (!KSMWebView2Host::IsRuntimeAvailable()) {
    if (!smoke_test) {
      ShowRuntimePrompt(nullptr);
    }
    if (SUCCEEDED(com_result)) {
      CoUninitialize();
    }
    return 1;
  }

  INITCOMMONCONTROLSEX controls{};
  controls.dwSize = sizeof(controls);
  controls.dwICC = ICC_STANDARD_CLASSES;
  InitCommonControlsEx(&controls);

  WNDCLASSEXW window_class{};
  window_class.cbSize = sizeof(window_class);
  window_class.hInstance = instance;
  window_class.lpfnWndProc = WindowProc;
  window_class.lpszClassName = window_class_name.c_str();
  window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  window_class.hbrBackground = nullptr;
  window_class.hIcon =
      LoadApplicationIcon(instance, GetSystemMetrics(SM_CXICON),
                          GetSystemMetrics(SM_CYICON));
  window_class.hIconSm =
      LoadApplicationIcon(instance, GetSystemMetrics(SM_CXSMICON),
                          GetSystemMetrics(SM_CYSMICON));
  if (!RegisterClassExW(&window_class)) {
    return 1;
  }

  HWND window =
      CreateWindowExW(0, window_class_name.c_str(), kWindowTitle,
                      WS_OVERLAPPEDWINDOW,
                      CW_USEDEFAULT, CW_USEDEFAULT, ConfiguredWindowWidth(),
                      ConfiguredWindowHeight(),
                      nullptr, nullptr, instance, nullptr);
  if (!window) {
    return 1;
  }
  SendMessageW(window, WM_SETICON, ICON_BIG,
               reinterpret_cast<LPARAM>(window_class.hIcon));
  SendMessageW(window, WM_SETICON, ICON_SMALL,
               reinterpret_cast<LPARAM>(window_class.hIconSm));
  if (!KSMWindowFrame::Configure(
          window,
          kWindowDecorations,
          kWindowResizable,
          ConfiguredWindowMinWidth(),
          ConfiguredWindowMinHeight(),
          ConfiguredWindowMaxWidth(),
          ConfiguredWindowMaxHeight()
      )) {
    MessageBoxW(window, L"The application window frame could not be configured.",
                kWindowTitle, MB_OK | MB_ICONERROR);
    DestroyWindow(window);
    return 1;
  }

#if !defined(KASUMI_DEV_MODE)
  const auto executable_dir = ExecutableDirectory();
#endif
  std::filesystem::path web_root;
  std::vector<KSMWin32ResourceDescriptor> resource_descriptors;
  std::shared_ptr<KSMWebResourceProvider> web_resources;
#if !defined(KASUMI_DEV_MODE)
  const auto requested_web_root = CommandLineValue(L"--web-root");
#if defined(KASUMI_EXTERNAL_WEB)
  web_root = requested_web_root.value_or(executable_dir / L"web");
#else
  if (requested_web_root) {
    web_root = *requested_web_root;
  }
#endif
  if (!web_root.empty() &&
      !std::filesystem::is_regular_file(web_root / L"index.html")) {
    MessageBoxW(window, L"The web root does not contain index.html.",
                kWindowTitle, MB_OK | MB_ICONERROR);
    DestroyWindow(window);
    return 1;
  }
#endif

  const auto local_data = LocalDataDirectory();
  if (!local_data) {
    MessageBoxW(window, L"The local application data directory is unavailable.",
                kWindowTitle, MB_OK | MB_ICONERROR);
    DestroyWindow(window);
    return 1;
  }
  const auto requested_data = CommandLineValue(L"--user-data-folder");
  std::filesystem::path webview_data;
  if (requested_data) {
    webview_data = *requested_data;
  } else if (smoke_test) {
    webview_data =
        *local_data / L"WebView2Smoke" / std::to_wstring(GetCurrentProcessId());
  } else {
    webview_data = *local_data / L"WebView2";
  }

  std::shared_ptr<KSMFileSystem> file_system;
#if defined(KASUMI_EXTERNAL_WEB)
  file_system = std::make_shared<KSMFileSystem>(
      *local_data / L"data", *local_data / L"cache", *local_data / L"tmp",
      web_root / L"res", web_root / L"assets");
#elif defined(KASUMI_DEV_MODE)
  file_system = std::make_shared<KSMFileSystem>(
      *local_data / L"data", *local_data / L"cache", *local_data / L"tmp",
      std::filesystem::path(), std::filesystem::path());
#else
  if (web_root.empty()) {
    resource_descriptors = kasumi_app::embedded::Resources();
    web_resources = std::make_shared<KSMWin32ResourceProvider>(
        instance, resource_descriptors);
  }
  if (web_resources) {
    file_system = std::make_shared<KSMFileSystem>(
        *local_data / L"data", *local_data / L"cache", *local_data / L"tmp",
        std::filesystem::path(), std::filesystem::path(),
        [web_resources](bool is_asset, const std::string &path) {
          const std::string prefix = is_asset ? "assets/" : "res/";
          const auto resource = web_resources->Read(prefix + path);
          if (!resource) {
            return std::optional<KSMFileSystem::ReadOnlyResource>();
          }
          return std::optional<KSMFileSystem::ReadOnlyResource>(
              KSMFileSystem::ReadOnlyResource{resource->mime_type,
                                              resource->data});
        },
        [web_resources](bool is_asset, const std::string &path) {
          const std::string prefix = is_asset ? "assets/" : "res/";
          return web_resources->List(prefix + path);
        });
  } else {
    file_system = std::make_shared<KSMFileSystem>(
        *local_data / L"data", *local_data / L"cache", *local_data / L"tmp",
        web_root / L"res", web_root / L"assets");
  }
#endif

 auto host = std::unique_ptr<KSMWebView2Host>(new KSMWebView2Host(
 window, file_system, ConfiguredShellOrigins(),
 web_root, webview_data, smoke_test, web_resources, start_url, dev_mode,
 KASUMI_APP_VERSION, ConfiguredCommands(), kWindowDecorations,
 KasumiAppPlugins(),
 ConfiguredPermissions(), ConfiguredHttpOrigins(),
 ConfiguredWindowBackgroundColor(), ConfiguredErrorPageOptions(),
 ConfiguredFrameworkPlugins(), ConfiguredAppPlugins()));

  KSMWebView2Host *host_pointer = host.get();
  active_host = host_pointer;
  if (deep_link) {
    const std::string url = ToUtf8(*deep_link);
    if (!url.empty()) {
      host->PushDeepLink(url);
    }
  }
  if (!host->Initialize(
          [window, smoke_test, show_command, host_pointer](
              bool success,
              const std::string &error
          ) {
            if (success) {
              // 冒烟测试同样保持窗口可见：隐藏窗口会让 WebView2 渲染器被
              // 后台节流，导致页面脚本与消息通道停滞、冒烟无法完成。
              return;
            }
            if (smoke_test) {
              PostQuitMessage(1);
              return;
            }
            ShowWindow(window, show_command);
            UpdateWindow(window);
            std::wstring message = ToWide(error);
            const std::wstring log_path =
                ToWide(host_pointer->last_log_path());
            if (!log_path.empty()) {
              message += L"\n\n日志文件:\n" + log_path;
            }
            MessageBoxW(window, message.c_str(), kWindowTitle,
                        MB_OK | MB_ICONERROR);
          })) {
    if (!smoke_test) {
      ShowWindow(window, show_command);
      UpdateWindow(window);
    } else {
      host.reset();
      DestroyWindow(window);
      return 1;
    }
  }

  if (smoke_test) {
    // 后台/被遮挡的 WebView2 渲染器会被节流，冒烟脚本无法在超时内执行。
    // 冒烟时把窗口短暂置于前台，保证渲染器活跃后再由脚本自行退出。
    ShowWindow(window, SW_SHOWNORMAL);
    SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(window);
    SetTimer(window, kSmokeTestTimer, kSmokeTestTimeoutMs, nullptr);
  } else {
    ShowWindow(window, show_command);
  }
  UpdateWindow(window);

  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  active_host = nullptr;
  host->Close();
  host.reset();
  if (instance_mutex) {
    CloseHandle(instance_mutex);
  }
  const int result = static_cast<int>(message.wParam);
  if (SUCCEEDED(com_result)) {
    CoUninitialize();
  }
  return result;
}
