/*
 * Copyright (C) 2013-2014  LINK/2012 <dma_2012@hotmail.com>
 * Licensed under the MIT License, see LICENSE at top level directory.
 * 
 */
#include <stdinc.hpp>
#include "loader.hpp"
using namespace modloader;

/*
 *  Scoped logging for Install/Reinstall/Uninstall
 *  Logs when entering the scope (on construction) about the action starting
 *  and logs when going out of scope (on destructor) about the action success or failure. 
 */
struct FileInstallLog
{
    const Loader::FileInformation& file;    // File taking the action
    const char* action;                     // The action in action
    bool revaction;                         // Action success state
    
    FileInstallLog(const Loader::FileInformation& file, const char* action, bool revaction = false) :
                file(file), action(action), revaction(revaction)
    {
        loader.Log("%sing file \"%s\"", action, file.filepath());
    }
    
    ~FileInstallLog()
    {
        if(file.IsInstalled() == revaction)
            loader.Log("Failed to %s file \"%s\"", action, file.filepath());
    }
};


/*
 *  ModInformation::Scan
 *      Scans this mod in search of files added, updated and removed
 *      This method just searches, it doesn't install or uninstall anything, to install call parent->Update()
 */
void Loader::ModInformation::Scan()
{
    static auto modloader_subfolder = NormalizePath("modloader");
    ::scoped_mldir xdir(this->path.c_str());
    
    if(this->UpdateIgnoreStatus().IsIgnored())
        Log("\nIgnoring mod at \"%s\"", this->path.c_str());
    else
        Log("\nScanning files at \"%s\"...", this->path.c_str());

    // > Status here is Unchanged
    // Mark all current files as removed
    MarkStatus(this->files, Status::Removed);

    // Scan the directory checking out all files
    bool fine = this->IsIgnored()? true : FilesWalk("", "*.*", true, [this](FileWalkInfo& file)
    {
        auto filename = NormalizePath(file.filename);
        auto filedir  = NormalizePath(file.filebuf);
        auto filepath = this->path + filedir;

        // Nested Mod Loader folder...
        if(!parent.Profile().IsFilePathIgnored(filedir))
        {
            uint64_t uid;
            modloader::file m;
            ref_list<PluginInformation> callme;
            PluginInformation* handler;

            // This buffer setup is tricky but should work fine
            m.buffer       = filepath.data();
            m.pos_eos      = (uint8_t)(filepath.length());   // TODO make sure (len <= 255)?
            m.pos_filedir  = (uint8_t)(this->path.length()); // ^ 
            m.pos_filename = m.pos_filedir + (file.filename - file.filebuf);
            m.pos_filext   = m.pos_filedir + (file.filext - file.filebuf);
            m.hash         = modloader::hash(filepath.data() + m.pos_filename);
            
            // Setup other information
            m._rsv1   = 0;
            m.flags   = (std::underlying_type<FileFlags>::type)(file.is_dir? FileFlags::IsDirectory : FileFlags::None);
            m.behaviour = uid = -1;
            m.parent  = this;
            m.size    = file.size;
            m.time    = file.time;

            // Find a handler for this file
            handler = loader.FindHandlerForFile(m, callme);
            if(handler || !callme.empty())
            {
                file.recursive = false;     // Avoid FilesWalk recursion
                
                // Push the new file into our list
                auto ipair = files.emplace( std::piecewise_construct,
                                            std::forward_as_tuple(std::string(m.filedir())), 
                                            std::forward_as_tuple(*this, std::move(filepath), m, handler, std::move(callme)));
                
                auto& n = ipair.first->second;

                if(!ipair.second)
                {
                    // Update status checking if file changed
                    n.status = n.Update(m)? Status::Updated : Status::Unchanged;
                }
                else
                    n.status = Status::Added;
                
                Log("Found file [0x%.16" PRIX64 "] \"%s\" with handler \"%s\"",
                        n.behaviour,
                        file.filebuf,
                        n.handler? n.handler->name : callme.size()? "<callme>" : "<none>");
            }
            else
            {
                // Show no handler only if file isn't a directory, avoid spamming directories on the log
                if(!file.is_dir) Log("No handler or callme for file \"%s\"", file.filebuf);
            }
        }
        else
        {
            Log("Ignoring file \"%s\"", file.filebuf);
        }
        
        return true;
    });
    
    
    // Find the underlying status of this mod
    UpdateStatus(*this, this->files, fine);
    if(this->UpdatePriority() && this->status == Status::Unchanged)
        this->status = Status::Updated;
}


/*
 *  ModInformation::ExtinguishingNecessaryFiles
 *      Uninstall anything that has the status Removed
 *      This is usually called after a Scan
 *      Returns the behaviours successfully UNINSTALLED by this call
 */
void Loader::ModInformation::ExtinguishNecessaryFiles()
{
    if(this->status != Status::Unchanged)
    {
        Updating xup;
        bool logged_ex = false;

        auto LogExtinguishing = [&](const char* filepath)
        {
            if(!logged_ex) Log("Extinguishing some files from \"%s\"...", this->path.c_str());
            Log("Extinguishing file \"%s\"", filepath);
            logged_ex = true;
        };

        // Remove all files if this mod has been removed
        bool bRemoveAll = (this->status == Status::Removed);
        
        // Finds all removed files in this mod and uninstall them
        for (auto it = this->files.begin(); it != this->files.end(); )
        {
            FileInformation& file = it->second;
            BehvSet::value_type file_behv = { file.handler, file.behaviour };
            bool was_installed = file.IsInstalled();

            if(bRemoveAll || file.status == Status::Removed)
            {
                // File was removed from the filesystem, uninstall and erase from our internal list
                LogExtinguishing(file.filepath());
                if(file.Uninstall())
                {
                    it = this->files.erase(it);
                }
                else
                    ++it;
            }
            else
                ++it;
        }
    }
}

/*
 *  ModInformation::InstallNecessaryFiles
 *      Installs / Reinstalls anything that has the status Added or Updated
 *      This is usually called after a Scan and an UninstallNecessaryFiles
 */
void Loader::ModInformation::InstallNecessaryFiles()
{
    if(this->IsIgnored() == false)
    {
        Updating xup;
        Log(this->files.size()? "Updating state for \"%s\"..." : "No files in \"%s\"...", this->path.c_str());

        // Helper closure... Installs taking care of other installed priorities.
        auto TryInstall = [](FileInformation& file)
        {
            FileInformation* installed = file.handler ? file.handler->FindFileWithBehaviour(file.behaviour) : nullptr;
            const bool differentMod = installed && installed->parent.GetName() != file.parent.GetName();
            if(installed && (SimplePriorityPred<ModInformation>()(file.parent, installed->parent) == true))
            {
                // Don't install, the currently installed file has priority over this one
                if(differentMod)
                    Log("Compatibility: skip duplicate file \"%s\" from mod \"%s\" (already provided by mod \"%s\", lower priority)",
                        file.filepath(), file.parent.GetName().c_str(), installed->parent.GetName().c_str());
            }
            else
            {
                // Install, either there's no file installed with this behaviour or this file has
                // priority over the installed one
                if(differentMod)
                    Log("Compatibility: mod \"%s\" overrides duplicate file \"%s\" (was mod \"%s\", higher priority)",
                        file.parent.GetName().c_str(), file.filepath(), installed->parent.GetName().c_str());
                file.Install();
            }
        };

        for (auto it = this->files.begin(); it != this->files.end(); ++it)
        {
            FileInformation& file = it->second;

            if(file.status == Status::Added || file.status == Status::Updated)
            {
                if(file.installed)
                    file.Reinstall();
                else
                    TryInstall(file);
            }
            else if(file.status == Status::Unchanged)
            {
                if(file.handler && !file.installed)
                    TryInstall(file);
            }
        }
    }
}

/*
 *  ModInformation::UpdateIgnoreStatus
 *      Updates the state of 'this->ignore' depending upon the parent folder ignore list.
 */
Loader::ModInformation& Loader::ModInformation::UpdateIgnoreStatus()
{
    this->ignored = parent.Profile().IsIgnored(this->GetName());
    return *this;
}

/*
 *  ModInformation::UpdatePriority
 *      Updates the state of 'this->priority' depending upon the parent folder priority list.
 *      Returns true if the priority changed or false otherwise.
 */
bool Loader::ModInformation::UpdatePriority()
{
    auto priority = parent.Profile().GetPriority(this->name);
    if(this->priority != priority)
    {
        this->priority = priority;
        return true;
    }
    return false;
}







/*
 *  FileInformation::Update
 *      Updates the state of this file based on the newer @m
 *      Returns whether the file changed since the last update
 */
bool Loader::FileInformation::Update(const modloader::file& m)
{
    if (this->has_changed(m))
    {
        this->time = m.time;
        this->size = m.size;

        // Behaviour cannot change between updates!!!!
        if (this->behaviour != m.behaviour)
        {
            Error("Behaviour of file \"%s\" changed during update.", this->filepath());
            return false;
        }
        return true;
    }
    return false;
}


// Parent mod name / priority accessors (ModInformation is complete here).
const std::string& Loader::FileInformation::ParentName() const { return parent.GetName(); }
uint32_t Loader::FileInformation::ParentPriority() const { return parent.priority; }


namespace {
// Mod-bundled prerequisite/loader files that usually already exist in the game dir.
bool IsRedundantBundledPrerequisiteName(const char* filename)
{
    std::string n = filename ? filename : "";
    for(char& c : n) if(c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    // Only .asi prerequisites matter: .dll/.ini have no handler, so modloader never tracks/installs them.
    if(n.size() < 4 || n.compare(n.size() - 4, 4, ".asi") != 0) return false;
    if(n == "modloader.asi") return true;
    if(n.compare(0, 11, "silentpatch") == 0) return true;
    if(n.find("widescreenfix") != std::string::npos) return true;
    if(n.find(".limitadjuster") != std::string::npos) return true;
    if(n.find(".windowedmode") != std::string::npos) return true;
    if(n.find("cleo.asi") != std::string::npos) return true;
    return false;
}

// Is a file with this name already present in the game's ASI search roots?
// (root, scripts\, plugins\) -- catches duplicates placed at a different location than the mod's.
bool GameDirHasPrerequisiteFile(const std::string& gameDir, const char* filename)
{
    static const char* const kSubdirs[] = { "", "scripts\\", "plugins\\" };
    for(const char* sub : kSubdirs)
        if(GetFileAttributesA((gameDir + sub + filename).c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    return false;
}
} // namespace


/*
 *  FileInformation::Install
 *      Installs this file into the game
 */
bool Loader::FileInformation::Install()
{
    Updating xup;
    FileInstallLog xlog(*this, "Install");
    
    // Make sure file is not installed, otherwise something is very wrong
    if(this->installed)
        FatalError("Install failed because file is already installed");

    // Compatibility: block a mod-bundled prerequisite only if the install TARGET
    // (path relative to the mod folder) already exists in the game dir. filepath()
    // is the source path inside the mod folder, so it must not be used here.
    if(IsRedundantBundledPrerequisiteName(this->filename()))
    {
        std::string gameDir = GetMLDirPath("");
        if(!gameDir.empty() && gameDir.back() != '\\' && gameDir.back() != '/') gameDir += '\\';
        if(GameDirHasPrerequisiteFile(gameDir, this->filename()))
        {
            // De-duplicate the log per (mod, filename) so it does not repeat every launch.
            static std::string s_logged;
            const std::string key = this->ParentName() + "\\" + this->filename() + ";";
            if(s_logged.find(key) == std::string::npos)
            {
                s_logged += key;
                Log("Compatibility: block bundled prerequisite \"%s\" from mod \"%s\" (already present in game dir root/scripts/plugins)",
                    this->filepath(), this->ParentName().c_str());
            }
            this->status = Status::Unchanged;
            return false;
        }
    }
    
    // Install with the main handler then with callme handlers
    if((this->installed = this->handler? handler->Install(*this) : true))
    {
        for(auto& p : this->callme) p.get().Install(*this);
    }
    
    // Refresh state
    this->status = Status::Unchanged;
    return this->installed;
}

/*
 *  FileInformation::Reinstall
 *      Reinstalls this file previosly installed but updated
 */
bool Loader::FileInformation::Reinstall()
{
    if(this->installed)
    {
        Updating xup;
        FileInstallLog xlog(*this, "Reinstall");
        
        // Reinstall with the main handler then with callme handlers
        if((this->installed = this->handler? handler->Reinstall(*this) : true))
        {
            for(auto& p : this->callme) p.get().Reinstall(*this);
        }
    }
    else
    {
        Log("Warning: Reinstall called with non installed file, calling Install...");
        return this->Install();
    }
        
    // Refresh state
    this->status = Status::Unchanged;
    return this->installed;
}

/*
 *  FileInformation::Uninstall
 *      Uninstalls this file previosly installed
 */
bool Loader::FileInformation::Uninstall()
{
    if(this->installed)
    {
        Updating xup;
        FileInstallLog xlog(*this, "Uninstall", true);
        
        // Uninstall with the main handler then with callme handlers
        if((this->installed = this->handler? !handler->Uninstall(*this) : false) == false)
        {
            for(auto& p : this->callme) p.get().Uninstall(*this);
        }
    }
    
    // Refresh state
    this->status = Status::Unchanged;
    return !this->installed;
}
