#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// Semua pengaturan disimpan sebagai angka bulat di settings.ini.
struct Settings {
    int scaleMode    = 0;    // 0 = FIT, 1 = INTEGER, 2 = STRETCH
    int smooth       = 0;    // 0 = NEAREST, 1 = LINEAR
    int musicVol     = 70;   // 0..100
    int sfxVol       = 100;  // 0..100
    int ctrlStyle    = 0;    // 0 = DRAG, 1 = JOYSTICK
    int touchOpacity = 50;   // 0..100
    int touchSize    = 100;  // 60..160 (%)
    int dragSens     = 100;  // 50..200 (%)
    int autoFire     = 0;
    int showFps      = 0;
    int fpsCap       = 60;   // 30 atau 60
};

struct SettingKV {
    const char* key;
    int Settings::*ptr;
};

static const SettingKV kSettingKeys[] = {
    {"scaleMode", &Settings::scaleMode},
    {"smooth", &Settings::smooth},
    {"musicVol", &Settings::musicVol},
    {"sfxVol", &Settings::sfxVol},
    {"ctrlStyle", &Settings::ctrlStyle},
    {"touchOpacity", &Settings::touchOpacity},
    {"touchSize", &Settings::touchSize},
    {"dragSens", &Settings::dragSens},
    {"autoFire", &Settings::autoFire},
    {"showFps", &Settings::showFps},
    {"fpsCap", &Settings::fpsCap},
};

inline void loadSettings(Settings& s, const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        int v = atoi(eq + 1);
        for (const SettingKV& kv : kSettingKeys)
            if (strcmp(line, kv.key) == 0) s.*(kv.ptr) = v;
    }
    fclose(f);
}

inline void saveSettings(const Settings& s, const std::string& path) {
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return;
    for (const SettingKV& kv : kSettingKeys) fprintf(f, "%s=%d\n", kv.key, s.*(kv.ptr));
    fclose(f);
}
