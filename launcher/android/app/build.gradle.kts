plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

val ksmPackageName = providers.gradleProperty("ksmPackageName")
    .orElse("cn.xbase.launcher")
    .get()
val ksmVersion = providers.gradleProperty("ksmVersion")
    .orElse("0.1.3-rc")
    .get()
fun csvProperty(name: String, fallback: String): List<String> =
    providers.gradleProperty(name)
        .orElse(fallback)
        .get()
        .split(',')
        .map { value -> value.trim() }
        .filter { value -> value.isNotEmpty() }

fun stringArrayLiteral(values: List<String>): String =
    values.joinToString(prefix = "{", postfix = "}", separator = ", ") { value ->
        val escaped = value
            .replace("\\", "\\\\")
            .replace("\"", "\\\"")
        "\"$escaped\""
    }

val ksmCommands = csvProperty("ksmCommands", "ping,capabilities.query,app.getInfo,device.getInfo,fs.readText,fs.writeText,fs.exists,fs.remove,fs.readDir,fs.mkdir,fs.stat,fs.appendText,fs.copy,fs.move,fs.readBytes,fs.writeBytes,dialog.message,dialog.confirm,dialog.openFile,dialog.saveFile,clipboard.readText,clipboard.writeText,notification.show,permission.request,event.subscribe,event.unsubscribe,window.close,shell.openExternal,shell.openPath,shell.showInFolder,app.singleInstance.state,app.singleInstance.focus,updater.check,updater.download,http.download,sql.drivers,sql.open,sql.query,sql.execute,sql.close,path.dirs,path.join,path.normalize,path.dirname,path.basename,path.extname,path.isAbsolute,store.get,store.set,store.delete,store.clear,store.keys,os.getInfo,log.write,app.exit,http.request,http.transfer.start,http.transfer.cancel,http.cookies.get,http.cookies.set,http.cookies.clear,dialog.openFolder,dialog.openFiles,fs.walk,fs.scope.release,media.probe,media.ffmpeg.detect,media.ffmpeg.validate,audio.devices.list,audio.devices.set,audio.output.getMode,audio.eq.set,audio.speed.set,audio.probe,audio.load,audio.play,audio.pause,audio.stop,audio.seek,audio.volume.set,audio.state.get,mediaSession.update,mediaSession.clear,event.emit,updater.install,app.openDevtools,app.deepLink.getPending")
val ksmFrameworkPlugins = csvProperty("ksmFrameworkPlugins", "")
val ksmAppPlugins = csvProperty("ksmAppPlugins", "")
val ksmPermissions = csvProperty("ksmPermissions", "")
val ksmShellAllowedOrigins = csvProperty("ksmShellAllowedOrigins", "")
val ksmHttpAllowedOrigins = csvProperty("ksmHttpAllowedOrigins", "")
val ksmWebViewProductionEntry = providers.gradleProperty("ksmWebViewProductionEntry")
    .orElse("https://app.local/index.html")
    .get()
val ksmWebViewDevelopmentEntries = csvProperty(
    "ksmWebViewDevelopmentEntries",
    "http://localhost:5173/index.html,http://localhost:5173/,http://localhost:5173"
)
val ksmWebViewSupportedHtmlFiles = csvProperty(
    "ksmWebViewSupportedHtmlFiles",
    "index.html"
)
val ksmLauncherIcon = providers.gradleProperty("ksmLauncherIcon")
    .orElse("@android:drawable/sym_def_app_icon")
    .get()
val releaseKeystore = System.getenv("KASUMI_ANDROID_KEYSTORE")
    ?.takeIf { it.isNotBlank() }
    ?.let { file(it) }
    ?.takeIf { it.isFile }
val releaseStorePassword = System.getenv("KASUMI_ANDROID_KEYSTORE_PASSWORD")
val releaseKeyAlias = System.getenv("KASUMI_ANDROID_KEY_ALIAS")
val releaseKeyPassword = System.getenv("KASUMI_ANDROID_KEY_PASSWORD")
val hasReleaseSigning =
    releaseKeystore != null &&
        !releaseStorePassword.isNullOrBlank() &&
        !releaseKeyAlias.isNullOrBlank() &&
        !releaseKeyPassword.isNullOrBlank()

android {
    namespace = "cn.xbase.launcher"
    compileSdk = 36

    defaultConfig {
        applicationId = ksmPackageName
        minSdk = 24
        targetSdk = 34
        versionCode = 1
        versionName = ksmVersion
        manifestPlaceholders["ksmLauncherIcon"] = ksmLauncherIcon
        buildConfigField(
            "String[]",
            "KSM_COMMANDS",
            stringArrayLiteral(ksmCommands)
        )
        buildConfigField(
            "String[]",
            "KSM_FRAMEWORK_PLUGINS",
            stringArrayLiteral(ksmFrameworkPlugins)
        )
        buildConfigField(
            "String[]",
            "KSM_APP_PLUGINS",
            stringArrayLiteral(ksmAppPlugins)
        )
        buildConfigField(
            "String[]",
            "KSM_PERMISSIONS",
            stringArrayLiteral(ksmPermissions)
        )
        buildConfigField(
            "String[]",
            "KSM_SHELL_ALLOWED_ORIGINS",
            stringArrayLiteral(ksmShellAllowedOrigins)
        )
        buildConfigField(
            "String[]",
            "KSM_HTTP_ALLOWED_ORIGINS",
            stringArrayLiteral(ksmHttpAllowedOrigins)
        )
        buildConfigField(
            "String",
            "KSM_WEBVIEW_PRODUCTION_ENTRY",
            "\"${ksmWebViewProductionEntry.replace("\\", "\\\\").replace("\"", "\\\"")}\""
        )
        buildConfigField(
            "String[]",
            "KSM_WEBVIEW_DEVELOPMENT_ENTRIES",
            stringArrayLiteral(ksmWebViewDevelopmentEntries)
        )
        buildConfigField(
            "String[]",
            "KSM_WEBVIEW_SUPPORTED_HTML_FILES",
            stringArrayLiteral(ksmWebViewSupportedHtmlFiles)
        )
    }

    signingConfigs {
        if (hasReleaseSigning) {
            create("release") {
                storeFile = releaseKeystore
                storePassword = releaseStorePassword
                keyAlias = releaseKeyAlias
                keyPassword = releaseKeyPassword
                enableV1Signing = true
                enableV2Signing = true
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            if (hasReleaseSigning) {
                signingConfig = signingConfigs.getByName("release")
            }
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    buildFeatures {
        buildConfig = true
    }

    sourceSets {
        getByName("main") {
            assets.srcDir("../../frontend/dist")
            res.srcDir("../../.ksm/android-res")
        }
    }
}

dependencies {
    implementation("dev.kasumi:kasumi:26.11.15")
}
