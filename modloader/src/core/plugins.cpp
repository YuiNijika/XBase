/*
 * Copyright (C) 2013-2014  LINK/2012 <dma_2012@hotmail.com>
 * Licensed under the MIT License, see LICENSE at top level directory.
 * 
 */
#include <stdinc.hpp>
#include "loader.hpp"
#include <fstream>
#include <iterator>
#include <map>
using namespace modloader;

namespace {
// Read boolean entries from the XBase central config <game>\XBase\Library\config.json.
// The schema is fixed and simple, so use a tiny scanner instead of adding a JSON dep.
void ReadCentralConfigBools(const std::string& gamePath, std::map<std::string, bool>& out)
{
    std::ifstream file(gamePath + "XBase\\Library\\config.json");
    if(!file) return;
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::size_t i = 0;
    while((i = text.find('"', i)) != std::string::npos)
    {
        const std::size_t keyBegin = i + 1;
        const std::size_t keyEnd = text.find('"', keyBegin);
        if(keyEnd == std::string::npos) break;
        const std::string key = text.substr(keyBegin, keyEnd - keyBegin);
        const std::size_t colon = text.find(':', keyEnd);
        if(colon == std::string::npos) break;
        std::size_t value = colon + 1;
        while(value < text.size() && (text[value] == ' ' || text[value] == '\t'
            || text[value] == '\r' || text[value] == '\n')) ++value;
        if(text.compare(value, 4, "true") == 0) { out[key] = true; i = value + 4; }
        else if(text.compare(value, 5, "false") == 0) { out[key] = false; i = value + 5; }
        else i = keyEnd + 1;
    }
}

// "gta3\\std.asi.dll" -> "std.asi" so it can match plugin switches in the config.
std::string PluginLogicalName(const std::string& filepath)
{
    std::string name = filepath;
    const std::size_t slash = name.find_last_of("\\/");
    if(slash != std::string::npos) name = name.substr(slash + 1);
    if(name.size() > 4)
    {
        std::string ext = name.substr(name.size() - 4);
        for(char& c : ext) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
        if(ext == ".dll") name.resize(name.size() - 4);
    }
    return name;
}
} // namespace

/*
 * Loader::LoadPlugins
 *      Loads all plugins at plugins directory
 */
void Loader::LoadPlugins()
{
    Log("\nLooking for plugins...");
    
    if(this->bEnablePlugins)
    {
        std::map<std::string, bool> central;
        ReadCentralConfigBools(this->gamePath, central);
        if(central.count("enabled") && !central["enabled"])
        {
            Log("XBase Library/config.json: modloader.enabled=false, plugins skipped");
            return;
        }

        ::scoped_mldir xdir(this->pluginPath.c_str());
        
        // Read plugins priority
        {
            linb::ini ini;

            // Make sure we have plugins.ini ....
            CopyFileA(pluginConfigDefault.c_str(), pluginConfigFilename.c_str(), TRUE);

            if(ini.load_file("plugins.ini"))
            {
                Log("Reading plugins.ini");
                // Check out plugins priority overrides
                for(auto& pair : ini["Priority"])
                    plugins_priority.emplace(NormalizePath(pair.first), std::stoi(pair.second));
            }
            else Log("Failed to read plugins.ini");
        }
                
                
        // Iterate on each dll plugin and load it; central config can disable by plugin name
        // (including prerequisite components bundled with a mod).
        FilesWalk("", "*.*", true, [this, &central](FileWalkInfo& file)
        {
            if(!file.is_dir && !strcmp(file.filext, "dll", false))
            {
                const std::string logical = PluginLogicalName(file.filepath);
                auto it = central.find(logical);
                if(it != central.end() && !it->second)
                    Log("XBase config: plugin \"%s\" disabled, skipped", logical.c_str());
                else
                    LoadPlugin(file.filepath);
            }
            return true;
        });
    }
}

/*
 * Loader::UnloadPlugins
 *      Unloads all plugins
 */
void Loader::UnloadPlugins()
{
    for(auto& plugin : refs(this->plugins)) this->UnloadPlugin(plugin);
}

/*
 * Loader::LoadPlugin
 *      Loads the plugin dll @filename
 */
bool Loader::LoadPlugin(std::string filename)
{
    ::scoped_mldir xdir(this->pluginPath.c_str());
    
    uint8_t major, minor, revision;
    const char* modulename = filename.c_str();
    int priority = -1;
    bool failed = false;
    HMODULE module;

    // Validate the plugin version to make sure it's compatible
    auto ValidateVersion = [&modulename, &major, &minor, &revision](modloader_fGetLoaderVersion GetLoaderVersion)
    {
        // Since 0.2.x we have GetLoaderVersion to make sure compatibility is fine
        if(GetLoaderVersion == nullptr)
        {
            Log("Warning: Failed to load module \"%s\", missing GetLoaderVersion. Plugin possibily compiled for an older version of Mod Loader.", modulename);
            return false;
        }
        else
        {
            GetLoaderVersion(&major, &minor, &revision);
        }

        // Check version incompatibilities
        if (minor < 2) // 0.2.x introduces a different API set
        {
            Log("Warning: Failed to load module \"%s\", plugin was compiled for an older version of Mod Loader.", modulename);
            return false;
        }
        // Check if plugin was written to a (future) version of modloader, if so, we need to be updated
        else if (major > MODLOADER_VERSION_MAJOR
                 || (major == MODLOADER_VERSION_MAJOR && minor > MODLOADER_VERSION_MINOR))
        {
            Log("Warning: Failed to load module \"%s\", it requieres a newer version of Mod Loader!\nUpdate yourself at: %s",
                modulename, downurl);
            return false;
        }

        return true;
    };

    // Validates the plugin data to make sure it's usable
    auto ValidatePlugin = [&modulename](const modloader::plugin& data)
    {
        // Zero priority means "don't load"
        if (data.priority == 0)
        {
            Log("Plugin module \"%s\" will not be loaded. It's priority is zero", modulename);
            return false;
        }
        return true;
    };


    // Load the plugin module, use full path because we don't want to conflict with any other plugin with same name but different directory
    if(module = LoadLibraryA((this->modloaderPath + this->pluginPath + modulename).c_str()))
    {
        Log("Loading plugin module \"%s\"", modulename);
        auto GetLoaderVersion = (modloader_fGetLoaderVersion) GetProcAddress(module, "GetLoaderVersion");
        auto GetPluginData = (modloader_fGetPluginData) GetProcAddress(module, "GetPluginData");

        if(ValidateVersion(GetLoaderVersion))
        {
            // Allocate a new plugin information structure
            this->plugins.emplace_back(module, modulename, GetPluginData);
            PluginInformation& data = this->plugins.back();

            // Validate plugin to make sure it' ok to run it
            if(ValidatePlugin(data))
            {
                // We're almost there, setup some important data
                data.major     = major;
                data.minor     = minor;
                data.revision  = revision;
                data.version   = data.GetVersion? data.GetVersion(&data) : "";
                data.author    = data.GetAuthor? data.GetAuthor(&data) : "";

                Log("Plugin module \"%s\" loaded as %s %s %s %s",
                    modulename, data.name, data.version,
                    data.author ? "by" : "", data.author);

                // Startup and go!!!!
                if(this->StartupPlugin(this->plugins.back()))
                {
                    plugins.sort(PriorityPred<PluginInformation>());
                    this->RebuildExtensionMap();
                }
                return true;    // Here LoadPlugin is successful, even if StartupPlugin fails.
                                // StartupPlugin does it's own cleanup for failure :)
            }

            this->plugins.pop_back();
        }

        FreeLibrary(module);
    }
    else
        Log("Warning: Could not load plugin module \"%s\"", modulename);

    return false;
}


/*
 *  Loader::UnloadPlugin
 *      Unloads a specific plugin
 */
bool Loader::UnloadPlugin(PluginInformation& plugin)
{
    ::scoped_mldir xdir(this->pluginPath.c_str());
    
    Log("Unloading plugin \"%s\"", plugin.name);
    plugin.Shutdown();
    FreeLibrary( (HMODULE)(plugin.pModule) );
    this->plugins.remove(plugin);
    this->RebuildExtensionMap();
    
    return true;
}

/*
 * Loader::StartupPlugin
 *      Calls the plugin OnStartup method
 */
bool Loader::StartupPlugin(PluginInformation& plugin)
{
    ::scoped_mldir xdir(this->pluginPath.c_str());
    Log("Starting up plugin \"%s\"", plugin.name);
    if(!plugin.Startup())
    {
        Log("Warning: Failed to startup plugin \"%s\", unloading it.", plugin.name);
        this->UnloadPlugin(plugin);
        return false;
    }
    return true;
}

/*
 * Loader::RebuildExtensionMap
 *      Builds the extension optimization table
 */
void Loader::RebuildExtensionMap()
{
    // Clear the map and rebuild it
    extMap.clear();
    
    for(auto& plugin : this->plugins)
    {
        if(plugin.extable)
        {
            for(auto i = 0u; i < plugin.extable_len; ++i)
                extMap[plugin.extable[i]].emplace_back(plugin);
        }
    }
}


/*
 *  PluginInformation methods 
 */

// Wrappers around the C library...

bool Loader::PluginInformation::Startup()
{
    if(!(OnStartup && OnStartup(this)))
    {
        this->has_started = true;
        return true;
    }
    return false;
}

bool Loader::PluginInformation::Shutdown()
{
    if(this->has_started) return !(OnShutdown && OnShutdown(this));
    return true;
}

Loader::BehaviourType Loader::PluginInformation::FindBehaviour(modloader::file& m)
{
    return GetBehaviour? (BehaviourType) (GetBehaviour(this, &m)) : BehaviourType::No;
}

bool Loader::PluginInformation::InstallFile(const modloader::file& m)
{
    return base::InstallFile? !base::InstallFile(this, &m) : false;
}

bool Loader::PluginInformation::ReinstallFile(const modloader::file& m)
{
    return base::ReinstallFile? !base::ReinstallFile(this, &m) : false;
}

bool Loader::PluginInformation::UninstallFile(const modloader::file& m)
{
    return base::UninstallFile? !base::UninstallFile(this, &m) : false;
}

void Loader::PluginInformation::Update()
{
    if(base::Update) base::Update(this);
}


/*
 *  PluginInformation::FindFileWithBehaviour
 *      Finds the currently installed file that has the specified @behaviour  
 */
Loader::FileInformation* Loader::PluginInformation::FindFileWithBehaviour(uint64_t behaviour)
{
    auto it = behv.find(behaviour);
    return it != behv.end() ? it->second : nullptr;
}


/*
 *  PluginInformation::Install 
 *      Installs the specified @file using this plugin.
 */
bool Loader::PluginInformation::Install(FileInformation& file)
{
    if(this->IsMainHandlerFor(file))
    {
        // If any other file with the same behaviour present, uninstall it
        if(FileInformation* old = this->FindFileWithBehaviour(file.behaviour))
        {
            if(old != &file && old->ParentName() != file.ParentName())
            {
                // Same target provided by a DIFFERENT mod: keep the higher priority one, block the rest.
                if(file.ParentPriority() <= old->ParentPriority())
                {
                    ::loader.Log("Compatibility: skip duplicate file \"%s\" from mod \"%s\" (already provided by mod \"%s\", priority %u<=%u)",
                                 file.filepath(), file.ParentName().c_str(), old->ParentName().c_str(),
                                 file.ParentPriority(), old->ParentPriority());
                    return false;
                }
                ::loader.Log("Compatibility: mod \"%s\" overrides duplicate file \"%s\" from mod \"%s\" (priority %u>%u)",
                             file.ParentName().c_str(), file.filepath(), old->ParentName().c_str(),
                             file.ParentPriority(), old->ParentPriority());
            }
            if(!old->Uninstall())
                return false;
        }

        if(this->InstallFile(file))
        {
            // Assign this file to it's behaviour
            if(!behv.emplace(file.behaviour, &file).second)
                FatalError("Behaviour emplace didn't took place at Install");
            return true;
        }
    }
    else // not main handler but a callme
        return this->InstallFile(file);

    return false;
}

/*
 *  PluginInformation::Uninstall 
 *      Uninstalls the specified @file using this plugin.
 */
bool Loader::PluginInformation::Uninstall(FileInformation& file)
{
    if(this->IsMainHandlerFor(file))
    {
        if(this->EnsureBehaviourPresent(file) && this->UninstallFile(file))
        {
            behv.erase(file.behaviour);
            return true;
        }
        return false;
    }
    else // not main handler but a callme
        return this->UninstallFile(file);

    return false;
}

/*
 *  PluginInformation::Reinstall 
 *      Reinstalls the specified @file using this plugin.
 */
bool Loader::PluginInformation::Reinstall(FileInformation& file)
{
    if(this->IsMainHandlerFor(file))
    {
        if(this->EnsureBehaviourPresent(file) && this->ReinstallFile(file))
            return true;

        // Somehow we failed to Reinstall, so Uninstall it instead.
        ::loader.Log("Warning: Failed to reinstall file '%s', uninstalling it instead...", file.filepath());
        if(file.Uninstall())
            return false;   // not installed anymore
        return true;    // still installed
    }
    else // not main handler but a callme
        return this->ReinstallFile(file);

    return false;
}

/*
 *  PluginInformation::EnsureBehaviourPresent 
 *      Ensures the specified @file behaviour is being used on this plugin.
 *      Always return true, in case of failure terminates the application.
 */
bool Loader::PluginInformation::EnsureBehaviourPresent(const FileInformation& file)
{
    if(behv.find(file.behaviour) == behv.end()) FatalError("EnsureBehaviourPresent failed");
    return true;
}
