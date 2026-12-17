#include "core/config.h"

namespace core {

ModConfig& ModConfig::Instance() {
    static ModConfig cfg;
    return cfg;
}

static constexpr WanzerPresetOption kWanzerPresets[] = {
    {"playerWAP",        "Volk (Experimental New-Type)", "wap001"},
    {"playerOldWAP",     "Zenith HW2 (Balanced Standard)", "wap002"},
    {"playerWAP_G",      "Zhelanie P3 (Garmoniya Heavy)", "wap003"},
    {"playerWAP_B",      "Zhelanie P3 (Variant B)", "wap003"},
    {"playerWAP_Broken", "Zhelanie P3 (Battle-Damaged)", "wap003_broken"},
};

static constexpr WeaponOption kArmWeapons[] = {
    {5010, "5010 - Machine Gun (600 ammo)", false},
    {5020, "5020 - Shotgun (30 ammo)", false},
    {5030, "5030 - Rifle (180 ammo)", false},
    {5032, "5032 - Rifle Heavy-Ammo (800 ammo)", false},
    {5300, "5300 - Arm Shield (10000 HP)", false},
    {5400, "5400 - Knuckle (Melee)", false},
    {5410, "5410 - Pile Bunker (12000 dmg)", false},
    {5420, "5420 - Rod (8000 dmg)", false},
    {5500, "5500 - Heavy Rifle (2H, 20000 armor dmg)", false},
    {5510, "5510 - Bazooka (2H, 15 ammo)", false},
    {5000, "5000 - [Arcade] MG 9999 ammo", false},
    {5029, "5029 - [Arcade] Shotgun 999 ammo", false},
    {5039, "5039 - [Arcade] Rifle 999 ammo", false},
    {5419, "5419 - [Arcade] Pile Bunker 999 ammo", false},
    {255,  "255  - (Empty Slot)", false},
};

static constexpr WeaponOption kShoulderWeapons[] = {
    {5100, "5100 - Missile Pod L (30 ammo)", true},
    {5101, "5101 - Missile Pod R (30 ammo)", true},
    {5200, "5200 - Railgun (20000 dmg, 8 ammo)", true},
    {5210, "5210 - Gatling Gun L (250 ammo)", true},
    {5211, "5211 - Gatling Gun R (250 ammo)", true},
    {5220, "5220 - Rocket Pod L (54 ammo)", true},
    {5221, "5221 - Rocket Pod R (54 ammo)", true},
    {5230, "5230 - Grenade Launcher L (24 ammo)", true},
    {5231, "5231 - Grenade Launcher R (24 ammo)", true},
    {5240, "5240 - [Proto] EMP Grenade L (5 ammo)", true},
    {5241, "5241 - [Proto] EMP Grenade R (5 ammo)", true},
    {5310, "5310 - Shoulder Shield L (30000 HP)", true},
    {5311, "5311 - Shoulder Shield R (30000 HP)", true},
    {255,  "255  - (Empty Slot)", true},
};

static constexpr MapOption kMapOptions[] = {
    {10,  "Ch010 - Plaza of Prayer", true},
    {20,  "Ch020 - Slum District: South Gate", false},
    {21,  "Ch021 - Slum District: South Gate (2)", false},
    {30,  "Ch030 - Greater Mark Highway", true},
    {40,  "Ch040 - Repkin East Bank", false},
    {50,  "Ch050 - Varenye Street", false},
    {60,  "Ch060 - Behind the Office Building", true},
    {70,  "Ch070 - Harbor Administration Bureau", true},
    {80,  "Ch080 - Slum District: Area D-12", true},
    {90,  "Ch090 - West Jaana District", true},
    {100, "Ch100 - Alova Harbor: Warehouse 3", true},
    {110, "Ch110 - Harbor Residences", true},
    {120, "Ch120 - New Town: Side Street", true},
    {130, "Ch130 - New Town: Main Street [All 4 Wanzers]", true},
    {140, "Ch140 - Dostoevskaya Street", true},
    {141, "Ch141 - Inside the Trispire", false},
    {800, "Dev800 - WAP Battle Test Level", true},
};

const WanzerPresetOption* GetWanzerPresets(size_t& count) {
    count = sizeof(kWanzerPresets) / sizeof(kWanzerPresets[0]);
    return kWanzerPresets;
}

const WeaponOption* GetArmWeapons(size_t& count) {
    count = sizeof(kArmWeapons) / sizeof(kArmWeapons[0]);
    return kArmWeapons;
}

const WeaponOption* GetShoulderWeapons(size_t& count) {
    count = sizeof(kShoulderWeapons) / sizeof(kShoulderWeapons[0]);
    return kShoulderWeapons;
}

const MapOption* GetMapOptions(size_t& count) {
    count = sizeof(kMapOptions) / sizeof(kMapOptions[0]);
    return kMapOptions;
}

}  // namespace core
