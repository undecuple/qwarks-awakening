// Library model: what library.json says (schema 1, written by tools/release/catalog.py) plus a little runtime state.
#pragma once
#include <string>
#include <vector>
#include <algorithm>
#include <map>
#include "json.h"
#include <SDL3/SDL.h>

enum class State { NotAdded, WrongVersion, NotPorted, ReadyToBuild, Building, Built, PortUpdated, NeedsAttention };

inline State parseState(const std::string& s) {
    if (s == "wrong_version") return State::WrongVersion;
    if (s == "not_ported") return State::NotPorted;
    if (s == "ready_to_build") return State::ReadyToBuild;
    if (s == "building") return State::Building;
    if (s == "built") return State::Built;
    if (s == "port_updated") return State::PortUpdated;
    if (s == "needs_attention") return State::NeedsAttention;
    return State::NotAdded;
}

struct ArtTex {  // loaded from the library entry's art paths (the player's own files); never fetched, never shipped
    SDL_Texture* colour = nullptr;
    SDL_Texture* grey = nullptr;  // desaturated and dimmed on the CPU at load
    int w = 0, h = 0;
    bool tried = false;
};

struct Game {
    std::string id, title, readme, reason, titleId, version, needsUpdate;
    std::string program;                    // the decrypted program's file name (engine `program`: EBOOT.elf, RC1.ppu.elf ...)
    int year = 0, order = 0;
    bool supported = false;
    bool untested = false;                  // a recognised release the port has not been built or run with (state not_ported)
    bool digital = false;                   // stage 0: a digital copy found, not yet supported (state not_ported)
    State state = State::NotAdded;
    std::string disc, update, eboot, saves; // files (empty = none recorded)
    std::map<std::string, std::string> overrides, sources, suggested;   // per slot (disc|update|eboot|saves), from the engine
    std::string ebootLevel, ebootTag, ebootMsg;   // the engine's EBOOT check (eboot_check: ok|warn|fail, tag, plain message)
    std::string artIcon, artBackground;     // paths (empty = none)
    long long igdbGame = 0; std::string igdbCover, igdbArtwork;   // parsed and kept; nothing is fetched yet
    // the catalogue's playability in this release (the same fields as the README badges), shown beside Build
    std::string playability, playabilityNote, playabilityChecked;
    std::string updLevel, updTag, updMsg;   // update_check: an installed update newer than the tested one
    bool hasBuild = false;
    std::string exe, builtPortVersion, exeSha, builtAt;
    std::string builtRelease, debugInfo, debugFile;   // build record release none | split | embedded
    bool hasEstimate = false; int estMinutes = 0; double estGb = 0;
    std::vector<Game> children;
    // runtime
    float colour = 0, colourTarget = 0;     // 0 = desaturated "not added" look, 1 = full colour
    ArtTex art;
};

// ENHANCEMENT: another project's recompiled game (library.json "unofficial", only when prefs.unofficial is "on"; engine:
// catalog.py unofficial_known / unofficial_entry). Launch only: the launcher never fetches, builds or patches it.
struct Unofficial {
    std::string id, title, project, url, licence, exeName, layout, requires_, exe, state, reason, warning;
};

struct Locations {   // library.json "locations"; empty/absent = default (the engine owns the file, the launcher only reads it)
    std::vector<std::string> libraryFolders, excluded, rpcs3Folders;
    bool rpcs3Auto = true;
    std::string build, saves, logs, artCache;
};

struct Library {
    std::string portVersion, generated, error;
    bool empty = false;   // read fine but lists no game (the Library shows "No games added yet")
    Locations loc;
    std::string theme;   // library.json "prefs.theme": "system" (or absent), "light", "dark" (written by the engine's set-pref)
    std::string debugInfo, updateCheck;   // prefs.debug_info and prefs.update_check: "on" or off (absent)
    std::string interfaceSize;           // prefs.interface_size: "small", "large" or normal (absent); times the display's scale
    std::vector<Game> games;
    std::vector<std::string> scanProblems;   // library.json "scan_problems": files the scan found but could not read
    bool unofficialOn = false;               // prefs.unofficial == "on": the extra group is shown
    std::vector<Unofficial> unofficial;
};

inline Game parseGame(const Json& j) {
    Game g;
    g.id = j["id"].str(); g.title = j["title"].str(); g.year = j["year"].num(); g.order = j["order"].num();
    g.readme = j["readme_state"].str(); g.supported = j["supported"].boolean();
    g.state = parseState(j["state"].str()); g.reason = j["reason"].str(); g.untested = j["untested"].boolean();
    g.digital = j["digital"].boolean();
    g.titleId = j["title_id"].str(); g.version = j["version"].str(); g.needsUpdate = j["needs_update"].str();
    g.program = j["program"].str(); if (g.program.empty()) g.program = "EBOOT.elf";   // an older library.json (no program field)
    g.disc = j["files"]["disc"].str(); g.update = j["files"]["update"].str(); g.eboot = j["files"]["eboot"].str();
    g.saves = j["files"]["saves"].str();
    for (const char* slot : {"disc", "update", "eboot", "saves"}) {
        if (!j["overrides"][slot].isNull()) g.overrides[slot] = j["overrides"][slot].str();
        if (!j["sources"][slot].isNull()) g.sources[slot] = j["sources"][slot].str();
        if (!j["suggested"][slot].isNull()) g.suggested[slot] = j["suggested"][slot].str();
    }
    g.ebootLevel = j["eboot_check"]["level"].str(); g.ebootTag = j["eboot_check"]["tag"].str(); g.ebootMsg = j["eboot_check"]["message"].str();
    g.artIcon = j["art"]["icon"].str(); g.artBackground = j["art"]["background"].str();
    g.igdbGame = (long long)j["igdb"]["game"].dbl(0); g.igdbCover = j["igdb"]["cover"].str(); g.igdbArtwork = j["igdb"]["artwork"].str();
    if (!j["build"].isNull()) {
        g.hasBuild = true; g.exe = j["build"]["exe"].str(); g.builtPortVersion = j["build"]["port_version"].str();
        g.exeSha = j["build"]["exe_sha256"].str(); g.builtAt = j["build"]["built_at"].str();
        g.builtRelease = j["build"]["release"].str(); g.debugInfo = j["build"]["debug_info"].str(); g.debugFile = j["build"]["debug_file"].str();
    }
    g.playability = j["playability"].str(); g.playabilityNote = j["playability_note"].str(); g.playabilityChecked = j["playability_checked"].str();
    g.updLevel = j["update_check"]["level"].str(); g.updTag = j["update_check"]["tag"].str(); g.updMsg = j["update_check"]["message"].str();
    if (!j["estimate"].isNull()) {
        g.hasEstimate = true; g.estMinutes = j["estimate"]["minutes"].num(); g.estGb = j["estimate"]["disk_gb"].dbl();
    }
    for (auto& c : j["children"].a) g.children.push_back(parseGame(c));
    std::sort(g.children.begin(), g.children.end(), [](const Game& a, const Game& b) { return a.order < b.order; });
    return g;
}

inline Library loadLibrary(const std::string& path) {
    Library lib;
    size_t n = 0;
    char* data = (char*)SDL_LoadFile(path.c_str(), &n);
    if (!data) { lib.error = "Could not read " + path; return lib; }
    std::string text(data, n); SDL_free(data);
    Json root; std::string err;
    if (!Json::parse(text, root, err)) { lib.error = "library.json is not valid JSON (" + err + ")"; return lib; }
    lib.portVersion = root["port_version"].str(); lib.generated = root["generated"].str();
    const Json& l = root["locations"];
    for (auto& x : l["library_folders"].a) lib.loc.libraryFolders.push_back(x.str());
    for (auto& x : l["excluded"].a) lib.loc.excluded.push_back(x.str());
    for (auto& x : l["rpcs3_folders"].a) lib.loc.rpcs3Folders.push_back(x.str());
    lib.loc.rpcs3Auto = l["rpcs3_auto"].boolean(true);
    lib.loc.build = l["build"].str(); lib.loc.saves = l["saves"].str(); lib.loc.logs = l["logs"].str(); lib.loc.artCache = l["art_cache"].str();
    lib.theme = root["prefs"]["theme"].str();
    lib.debugInfo = root["prefs"]["debug_info"].str(); lib.updateCheck = root["prefs"]["update_check"].str();
    lib.interfaceSize = root["prefs"]["interface_size"].str();
    lib.unofficialOn = root["prefs"]["unofficial"].str() == "on";
    if (lib.unofficialOn) for (auto& e : root["unofficial"].a) {
        Unofficial u;
        u.id = e["id"].str(); u.title = e["title"].str(); u.project = e["project"].str(); u.url = e["url"].str();
        u.licence = e["licence"].str(); u.exeName = e["exe_name"].str(); u.layout = e["layout"].str(); u.requires_ = e["requires"].str();
        u.exe = e["exe"].str(); u.state = e["state"].str(); u.reason = e["reason"].str(); u.warning = e["warning"].str();
        if (!u.id.empty()) lib.unofficial.push_back(u);
    }
    for (auto& g : root["games"].a) lib.games.push_back(parseGame(g));
    for (auto& x : root["scan_problems"].a) if (!x.str().empty()) lib.scanProblems.push_back(x.str());
    std::stable_sort(lib.games.begin(), lib.games.end(), [](const Game& a, const Game& b) { return a.order < b.order; });
    lib.empty = lib.games.empty();   // a valid library with no game: the launcher shows its empty state, not an error
    return lib;
}
