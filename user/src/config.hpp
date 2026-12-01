/* config.hpp - flat JSON settings for EggEngine. Hand-rolled parser, no deps. */
#pragma once

#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

struct GameProfile {
    float base_fov = 90.0f;
    float yaw      = 0.022f;
    float sens     = 1.0f;
};

struct RecoilShot { float x = 0.0f; float y = 0.0f; };

struct Settings {
    bool  aim_enabled  = true;
    float aim_speed    = 0.020f;
    float aim_min_step = 1.0f;
    float aim_max_step = 450.0f;
    float deadzone_px  = 3.0f;
    float jitter       = 0.35f;
    float fov_px       = 220.0f;

    bool  rcs_enabled  = true;
    float rcs_scale    = 0.90f;
    float rcs_interval = 100.0f;

    float sensitivity  = 1.0f;
    float fov          = 90.0f;
    float yaw          = 0.022f;

    int   capture_index = 0;
    int   aim_button    = 0x05;

    GameProfile game;
    std::vector<RecoilShot> recoil;
};

inline const char *EggFindKey(const std::string &json, const char *key)
{
    std::string pat = "\"";
    pat += key;
    pat += "\"";
    size_t p = json.find(pat);
    if (p == std::string::npos) return nullptr;
    p = json.find(':', p + pat.size());
    if (p == std::string::npos) return nullptr;
    return json.c_str() + p + 1;
}

inline bool EggGetNum(const std::string &json, const char *key, float &out)
{
    const char *p = EggFindKey(json, key);
    if (!p) return false;
    out = (float)atof(p);
    return true;
}

inline bool EggGetInt(const std::string &json, const char *key, int &out)
{
    const char *p = EggFindKey(json, key);
    if (!p) return false;
    out = atoi(p);
    return true;
}

inline bool EggGetBool(const std::string &json, const char *key, bool &out)
{
    const char *p = EggFindKey(json, key);
    if (!p) return false;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
    if (!strncmp(p, "true", 4))  { out = true;  return true; }
    if (!strncmp(p, "false", 5)) { out = false; return true; }
    out = (atoi(p) != 0);
    return true;
}

inline bool EggParseRecoil(const std::string &json, std::vector<RecoilShot> &out)
{
    const char *p = EggFindKey(json, "recoil");
    const char *end;
    if (!p) return false;
    end = json.c_str() + json.size();

    out.clear();
    while (p < end && *p != '[') ++p;
    if (p >= end) return false;
    ++p;

    while (p < end) {
        float vals[2] = {0.0f, 0.0f};
        int i;

        while (p < end && (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' || *p == '\t')) ++p;
        if (p >= end || *p == ']') break;
        if (*p != '[') { ++p; continue; }
        ++p;

        for (i = 0; i < 2 && p < end; ++i) {
            while (p < end && (*p == ' ' || *p == ',')) ++p;
            vals[i] = (float)atof(p);
            while (p < end && *p != ',' && *p != ']') ++p;
            if (p < end && *p == ',') ++p;
        }
        while (p < end && *p != ']') ++p;
        if (p < end) ++p;

        RecoilShot r;
        r.x = vals[0];
        r.y = vals[1];
        out.push_back(r);
    }
    return true;
}

inline std::string EggReadFile(const char *path)
{
    FILE *f = fopen(path, "rb");
    std::string s;
    long n;

    if (!f) return s;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0) {
        s.resize((size_t)n);
        if (fread(&s[0], 1, (size_t)n, f) != (size_t)n) s.clear();
    }
    fclose(f);
    return s;
}

inline void DefaultRecoil(Settings &cfg)
{
    static const float table[][2] = {
        {  0.0f,   0.0f}, {  0.0f,  -6.0f}, {  0.0f, -13.0f}, {  0.0f, -19.0f},
        { -1.0f, -24.0f}, { -2.0f, -28.0f}, { -3.0f, -31.0f}, { -4.0f, -33.0f},
        { -5.0f, -34.0f}, { -5.0f, -34.0f}, { -4.0f, -33.0f}, { -2.0f, -31.0f},
        {  1.0f, -28.0f}, {  4.0f, -25.0f}, {  6.0f, -22.0f}, {  7.0f, -19.0f},
        {  6.0f, -16.0f}, {  4.0f, -14.0f}, {  2.0f, -12.0f}, { -1.0f, -10.0f},
        { -3.0f,  -9.0f}, { -4.0f,  -8.0f}, { -4.0f,  -7.0f}
    };
    size_t i;

    cfg.recoil.clear();
    for (i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        RecoilShot r;
        r.x = table[i][0];
        r.y = table[i][1];
        cfg.recoil.push_back(r);
    }
}

inline void EggSyncProfile(Settings &cfg)
{
    cfg.game.base_fov = (cfg.fov > 1.0f) ? cfg.fov : 90.0f;
    cfg.game.yaw      = (cfg.yaw > 0.0f) ? cfg.yaw : 0.022f;
    cfg.game.sens     = (cfg.sensitivity > 0.0f) ? cfg.sensitivity : 1.0f;
}

inline bool LoadSettings(const char *path, Settings &cfg)
{
    std::string json = EggReadFile(path);

    if (json.empty()) { EggSyncProfile(cfg); return false; }

    EggGetBool(json, "aim_enabled",  cfg.aim_enabled);
    EggGetNum (json, "aim_speed",    cfg.aim_speed);
    EggGetNum (json, "aim_min_step", cfg.aim_min_step);
    EggGetNum (json, "aim_max_step", cfg.aim_max_step);
    EggGetNum (json, "deadzone_px",  cfg.deadzone_px);
    EggGetNum (json, "jitter",       cfg.jitter);
    EggGetNum (json, "fov_px",       cfg.fov_px);

    EggGetBool(json, "rcs_enabled",  cfg.rcs_enabled);
    EggGetNum (json, "rcs_scale",    cfg.rcs_scale);
    EggGetNum (json, "rcs_interval", cfg.rcs_interval);

    EggGetNum (json, "sensitivity",   cfg.sensitivity);
    EggGetNum (json, "fov",           cfg.fov);
    EggGetNum (json, "yaw",           cfg.yaw);
    EggGetInt (json, "capture_index", cfg.capture_index);
    EggGetInt (json, "aim_button",    cfg.aim_button);

    EggParseRecoil(json, cfg.recoil);
    if (cfg.recoil.empty()) DefaultRecoil(cfg);

    EggSyncProfile(cfg);
    return true;
}

inline bool SaveSettings(const char *path, const Settings &cfg)
{
    FILE *f = fopen(path, "wb");
    size_t i;

    if (!f) return false;

    fprintf(f, "{\"aim_enabled\":%s,\"aim_speed\":%.3f,\"aim_min_step\":%.2f,"
               "\"aim_max_step\":%.1f,\"deadzone_px\":%.2f,\"jitter\":%.2f,"
               "\"fov_px\":%.1f,\"rcs_enabled\":%s,\"rcs_scale\":%.2f,"
               "\"rcs_interval\":%.1f,\"sensitivity\":%.2f,\"fov\":%.1f,"
               "\"yaw\":%.4f,\"capture_index\":%d,\"aim_button\":%d,\"recoil\":[",
            cfg.aim_enabled ? "true" : "false", cfg.aim_speed, cfg.aim_min_step,
            cfg.aim_max_step, cfg.deadzone_px, cfg.jitter,
            cfg.fov_px, cfg.rcs_enabled ? "true" : "false", cfg.rcs_scale,
            cfg.rcs_interval, cfg.sensitivity, cfg.fov,
            cfg.yaw, cfg.capture_index, cfg.aim_button);

    for (i = 0; i < cfg.recoil.size(); ++i)
        fprintf(f, "%s[%.1f,%.1f]", i ? "," : "", cfg.recoil[i].x, cfg.recoil[i].y);

    fprintf(f, "]}\n");
    fclose(f);
    return true;
}
