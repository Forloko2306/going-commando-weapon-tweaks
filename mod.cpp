#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "openrac/games/rac2.hpp"
#include "openrac/mod.hpp"
#include <cstdio>
#include "menu-rows.hpp"
#include "model-scales.hpp"
#include "native-range.hpp"

namespace {

// OpenRAC refuses the whole tab when one of its rows has no name.
static_assert(kMenuRows.back().label != nullptr, "menu-rows.hpp counts more rows than it lists");

using openrac::gaddr;

struct Layout {
    gaddr hero, owned, equipped, experience, records, mobyTable;
};

Layout layoutFor(std::string_view disc) {
    if (disc == "pal") return {0x189EA0, 0x1A7B80, 0x1395E8, 0x1398E8, 0x239BA0, 0x1B1B5C};
    if (disc == "ntsc2") return {0x189E20, 0x1A7B00, 0x139568, 0x139868, 0x239B20, 0x1B1ADC};
    if (disc == "ntsc") return {0x189E20, 0x1A7AF8, 0x139568, 0x139868, 0x239BA0, 0x1B1B5C};
    throw openrac::Error("Unsupported Going Commando disc");
}

constexpr gaddr kRecordSize = 0xE0;
constexpr gaddr kModelClass = 0x14;
constexpr gaddr kNextVersion = 0x4A;
constexpr gaddr kProjectileSpeed = 0x50;
constexpr gaddr kFireRate = 0x54;
constexpr gaddr kPrimaryDamage = 0x70;
constexpr gaddr kSecondaryDamage = 0x74;
constexpr int kMaxRecord = 118;
constexpr gaddr kHeldMoby = 0x1220;
constexpr gaddr kHeldItem = 0x1248;
constexpr gaddr kVehicle = 0x22B4;
constexpr gaddr kHeroMoby = 0x2290;
constexpr gaddr kHeroAction = 0x2294;
constexpr gaddr kGroundFireTimer = 0x2534;
constexpr gaddr kActionFrame = 0x1B8;
constexpr gaddr kActionAnimFrame = 0xC38;
constexpr gaddr kActionAnimBusy = 0xC2C;
constexpr gaddr kMobySize = 0x100;
constexpr gaddr kMobyState = 0x20;
constexpr gaddr kMobyScale = 0x2C;
constexpr gaddr kMobyVars = 0x68;
constexpr gaddr kMobyClass = 0xAA;
constexpr gaddr kMobyUid = 0xB2;
constexpr gaddr kMobyOwner = 0xB8;
constexpr int kMaxMobySlots = 4096;

constexpr int kLancer = 30;
constexpr int kWrench = 10;
constexpr int kSheepinator = 16;
constexpr int kTeslaClaw = 18;
constexpr int kBlitzGun = 26;
constexpr int kPlasmaCoil = 28;
constexpr int kPlasmaStormClass = 1482;
// The charge data and live-effect counter in NTSC-U v2.00 Oozla.
constexpr gaddr kStormChargeStep = 0x1AF63C;
constexpr gaddr kStormEffectCount = 0x1AFD98;
constexpr int kLavaGun = 29;
constexpr int kMiniturret = 41;
constexpr int kWalloper = 53;
constexpr int kRyno = 44;
constexpr int kRynoRocket = 3799;
constexpr gaddr kMobyUpdate = 0x64;
constexpr int kWalloperPunch = 31;
constexpr std::uint8_t kQwarkStatuette = 49;
constexpr int kMeteorShot = 2862;
constexpr int kMeteorGunClass = 3161;
constexpr int kGravityBomb = 42;
constexpr int kLancerShot = 3070;
constexpr int kHeavyLancerShot = 3209;
constexpr int kMiniNukeShot = 3079;
constexpr gaddr kMiniNukeOwner = 0x30;
constexpr gaddr kTraceDistance = 0x30;
constexpr gaddr kTraceTicks = 0x38;
constexpr gaddr kTraceStep = 0x3C;
constexpr gaddr kSeekerTicks = 0x18;
constexpr gaddr kSeekerStep = 0x34;
constexpr gaddr kRocketSpeed = 0x18;
constexpr gaddr kHoverbombCruiseVelocity = 0x50;

enum class Flight { Throw, Decoy, Hoverbomb, Seeker, Rocket };

// The class validates the private variables before any shot is changed.
struct Projectile {
    int item, mobyClass;
    Flight flight;
};

constexpr std::array projectiles{
    Projectile{12, 121, Flight::Throw},
    Projectile{17, 203, Flight::Decoy},
    Projectile{24, 3329, Flight::Seeker},
    Projectile{25, 1496, Flight::Hoverbomb},
    Projectile{27, 1498, Flight::Rocket},
    Projectile{37, 3684, Flight::Throw},
    Projectile{kGravityBomb, 3300, Flight::Throw},
    Projectile{44, 3799, Flight::Rocket}
};

enum class Appearance { Game, Original, Upgraded };
enum class FireDelay { FollowGlobal, Game, None };

struct Weapon {
    int item;
    bool earnsXp;
    bool hasModels;
    bool secondaryDamage = false;
    bool dealsDamage = true;
};

constexpr std::array weapons{
    Weapon{9, true, false}, Weapon{kWrench, false, false, true}, Weapon{12, false, true}, Weapon{14, false, true},
    Weapon{16, true, true, false, false}, Weapon{17, false, true, false, false}, Weapon{18, false, true},
    Weapon{22, true, true}, Weapon{23, true, true}, Weapon{24, true, true},
    Weapon{25, true, true}, Weapon{26, true, true}, Weapon{27, true, true},
    Weapon{28, true, true, true}, Weapon{29, true, true, true}, Weapon{30, true, true},
    Weapon{31, true, false}, Weapon{32, true, true}, Weapon{37, true, true},
    Weapon{41, true, true}, Weapon{42, true, true, true}, Weapon{43, false, false},
    Weapon{44, false, false}, Weapon{45, true, false}, Weapon{53, false, true}
};

// These attacks use the weapon record's launch speed. Other projectiles use
// individual travel state, handled at the point where their shot is created.
constexpr std::array recordDistanceWeapons{9, 22, 23, 28, 31, 41};

bool pointer(gaddr address) {
    return address >= 0x100000 && address <= 0x1FFF000 && (address & 3) == 0;
}

void scaleThrow(openrac::Memory memory, gaddr vars, float multiplier) {
    // Scale horizontal travel and keep the vertical toss and gravity.
    for (const gaddr axis : {0u, 4u}) {
        memory.write(vars + axis, memory.read<float>(vars + axis) * multiplier);
    }
}

struct Changes {
    float damage = 1.0f;
    float distance = 1.0f;
    double xp = 1.0;
    Appearance appearance = Appearance::Game;
    FireDelay delay = FireDelay::FollowGlobal;
};

struct RecordChange {
    gaddr address = 0;
    float base = 0;
    float applied = 0;
};

struct HeldModel {
    gaddr address = 0;
    std::uint16_t uid = 0;
    std::int16_t model = -1;
    int slot = -1;
    int mesh = -1;
    std::array<float, 16> transform{};
};

struct Tweaks {
    openrac::Mod& mod;
    const Layout layout;
    std::array<Changes, 56> changes{};
    std::array<int, 56> previousXp{};
    std::vector<RecordChange> appliedRecords;
    std::bitset<kMaxMobySlots> adjustedShots;
    gaddr walloperAttacker = 0;
    int level = -1;
    std::uint32_t load = 0;
    bool experienceReady = false;
    bool recordsDirty = true;
    bool noFireDelay = false;
    bool rangeDirty = true;
    bool teslaPatched = false;
    bool rynoTried = false;
    NativeRange nativeRange;
    RecordChange teslaLock;
    RecordChange plasmaCharge;
    gaddr plasmaCountBias = 0;
    int wrenchModel = -1;
    HeldModel held;
    int retryDelay = 0;

    Tweaks(openrac::Mod& owner, Layout disc)
        : mod(owner), layout(disc), nativeRange(owner.version() == "ntsc2") {}

    ~Tweaks() {
        const auto play = mod.play_status();
        if (play.loads == load && play.level == level) restorePlasmaTiming(mod.memory());
    }

    void readSettings() {
        noFireDelay = mod.setting<bool>("no_fire_delay");
        const auto wrench = mod.setting<std::string>("weapon_10_model");
        wrenchModel = wrench == "8000" ? 71 : wrench == "10000" ? 6021 : wrench == "12000" ? 6022 : -1;
        for (const auto& weapon : weapons) {
            const auto prefix = "weapon_" + std::to_string(weapon.item);
            auto& config = changes[weapon.item];
            const auto delay = mod.setting<std::string>((prefix + "_delay").c_str());
            config.delay = delay == "none" ? FireDelay::None
                : delay == "game" ? FireDelay::Game : FireDelay::FollowGlobal;
            if (weapon.dealsDamage) config.damage = static_cast<float>(mod.setting<double>((prefix + "_damage").c_str()));
            if (weapon.earnsXp) config.xp = mod.setting<double>((prefix + "_xp").c_str());
            if (!weapon.hasModels) continue;
            const auto selection = mod.setting<std::string>((prefix + "_model").c_str());
            config.appearance = selection == "original" ? Appearance::Original
                : selection == "upgraded" ? Appearance::Upgraded : Appearance::Game;
        }
        for (const auto& projectile : projectiles) readDistance(projectile.item);
        for (const int item : recordDistanceWeapons) readDistance(item);
        readDistance(kLancer);
        for (const auto item : {kTeslaClaw, kBlitzGun, kLavaGun, kWalloper}) readDistance(item);
        recordsDirty = true;
        rangeDirty = true;
    }

    bool noDelayFor(int item) const {
        if (item <= 0 || item >= static_cast<int>(changes.size())) return false;
        const auto delay = changes[item].delay;
        return delay == FireDelay::None || (delay == FireDelay::FollowGlobal && noFireDelay);
    }

    static void changeRange(openrac::Memory memory, RecordChange& change, gaddr address,
                            float scale, float minimum, float maximum) {
        if (change.address != address) change = {};
        if (!pointer(address)) return;
        const auto current = memory.read<float>(address);
        const auto base = change.address != 0 && current == change.applied ? change.base : current;
        if (!std::isfinite(base) || base < minimum || base > maximum) return;
        const float target = base * scale;
        if (target != current) memory.write(address, target);
        change = {address, base, target};
    }

    void specialRanges(openrac::Memory memory) {
        if (mod.version() != "ntsc2") return;
        if (rangeDirty) {
            nativeRange.clear();
            teslaPatched = false;
            rynoTried = false;
            const auto apply = [&](int item, bool supported) {
                if (!supported) {
                    mod.info("Distance unavailable for weapon " + std::to_string(item)
                        + " on this level with the current OpenRAC build.");
                }
            };
            if (const auto scale = changes[kTeslaClaw].distance; scale != 1.0f) {
                teslaPatched = nativeRange.tesla(mod, level, scale);
                apply(kTeslaClaw, teslaPatched);
            }
            if (const auto scale = changes[kBlitzGun].distance; scale != 1.0f)
                apply(kBlitzGun, nativeRange.blitz(mod, level, scale));
            if (const auto scale = changes[kLavaGun].distance; scale != 1.0f)
                apply(kLavaGun, nativeRange.lava(mod, level, scale));
            const auto& walloper = changes[kWalloper];
            if (walloper.distance != 1.0f || walloper.damage != 1.0f) {
                if (!nativeRange.walloper(mod, level, walloper.distance, walloper.damage))
                    mod.info("Walloper punch adjustments are partly or fully unavailable on this level with the current OpenRAC build.");
            }
            rangeDirty = false;
        }

        const int heldItem = memory.read<int>(layout.hero + kHeldItem);
        if (!rynoTried && heldItem == kRyno && changes[kRyno].distance != 1.0f) rynoReach(memory);
        const auto tesla = teslaPatched && heldItem == kTeslaClaw ? changes[kTeslaClaw].distance : 1.0f;
        if ((tesla != 1.0f || teslaLock.address) && level >= 0 && level < static_cast<int>(std::size(rangeFunctions))) {
            const auto reach = rangeFunctions[level].teslaLock;
            if (reach) changeRange(memory, teslaLock, mod.relocate_level(level, reach), tesla, 6.0f, 30.0f);
        }
    }

    // The RYNO II's rockets are removed after 60 units whatever their speed, so the speed alone
    // does not take them farther. Each level has its own copy of their update: patch it when the
    // first rocket of the level flies.
    void rynoReach(openrac::Memory memory) {
        const auto table = mod.relocate(layout.mobyTable);
        const auto start = memory.read<gaddr>(table + 4);
        const auto end = memory.read<gaddr>(table + 8);
        if (!pointer(start) || end < start || end - start > kMaxMobySlots * kMobySize) return;
        for (auto moby = start; moby < end; moby += kMobySize) {
            if (memory.read<std::int16_t>(moby + kMobyClass) != kRynoRocket) continue;
            if (memory.read<std::uint8_t>(moby + kMobyState) >= 0x80) continue;
            const auto update = memory.read<gaddr>(moby + kMobyUpdate);
            if (!update) continue;
            rynoTried = true;
            if (!nativeRange.ryno(mod, update, changes[kRyno].distance)) {
                mod.info("RYNO II rocket reach unavailable on this level with the current OpenRAC build.");
            }
            return;
        }
    }

    void readDistance(int item) {
        const auto key = "weapon_" + std::to_string(item) + "_distance";
        const auto value = mod.setting<double>(key.c_str());
        // Include values saved by older versions. A Walloper sphere at ×50
        // exceeds the game's collision workspace on some levels.
        const double limit = item == kWalloper ? 25.0 : 5.0;
        changes[item].distance = std::isfinite(value) ? static_cast<float>(std::clamp(value, 0.5, limit)) : 1.0f;
    }

    static constexpr int kSheepItem = 16;

    // With NG++'s tiers, enemies killed while the Sheepinator is in hand (sheepified, or caught by
    // its exploding sheep) die with no weapon recorded (0 or 255), so the game gives the
    // Sheepinator no experience. Name it as their killer, as the game does without the tiers.
    void creditSheepKill(gaddr victim) {
        if (!pointer(victim)) return;
        const auto memory = mod.memory();
        if (memory.read<int>(layout.hero + kHeldItem) != kSheepItem) return;
        const auto vars = memory.read<gaddr>(victim + kMobyVars);
        if (!pointer(vars)) return;
        const auto health = memory.read<gaddr>(vars);
        if (!pointer(health)) return;
        const auto last = memory.read<std::uint8_t>(health + 0x17u);
        if (last == 0 || last == 0xFF) memory.write<std::uint8_t>(health + 0x17u, kSheepItem);
    }


    void creditWalloperKill(gaddr victim) {
        if (!pointer(walloperAttacker) || !pointer(victim) || victim == walloperAttacker) return;
        const auto memory = mod.memory();
        constexpr auto mobyFlags = 0x34u;
        constexpr auto hasHealth = 0x20u;
        if ((memory.read<std::uint16_t>(victim + mobyFlags) & hasHealth) == 0) return;
        const auto vars = memory.read<gaddr>(victim + kMobyVars);
        if (!pointer(vars)) return;
        const auto health = memory.read<gaddr>(vars);
        if (!pointer(health)) return;

        constexpr auto lastWeapon = 0x17u;
        constexpr auto lastAttacker = 0x18u;
        // Both punch hit paths can leave the Qwark Statuette's item ID. The
        // statuette itself deals no damage. Check the recorded attacker even
        // if Ratchet has switched weapons by the time the enemy dies.
        if (memory.read<std::uint8_t>(health + lastWeapon) == kQwarkStatuette
            && memory.read<gaddr>(health + lastAttacker) == walloperAttacker) {
            memory.write<std::uint8_t>(health + lastWeapon, kWalloper);
        }
    }

    void adjustUnreportedShots(openrac::Memory memory) {
        const int item = memory.read<int>(layout.hero + kHeldItem);
        const bool lancer = item == kLancer && changes[kLancer].distance != 1.0f;
        const bool nuke = item == kGravityBomb && changes[kGravityBomb].distance != 1.0f;
        const bool meteor = item == kLavaGun && changes[kLavaGun].distance != 1.0f;
        if (!lancer && !nuke && !meteor && adjustedShots.none()) return;

        const auto table = mod.relocate(layout.mobyTable);
        const auto start = memory.read<gaddr>(table + 4);
        const auto end = memory.read<gaddr>(table + 8);
        if (!pointer(start) || end < start || end - start > kMaxMobySlots * kMobySize) return;

        // These engine attacks do not consistently emit a weapon shot callback.
        // Track active slots so each projectile is changed only once per launch.
        std::bitset<kMaxMobySlots> live;
        const auto hand = memory.read<gaddr>(layout.hero + kHeldMoby);
        for (auto moby = start; moby < end; moby += kMobySize) {
            const int kind = memory.read<std::int16_t>(moby + kMobyClass);
            const bool miniNuke = kind == kMiniNukeShot;
            const bool meteorShot = kind == kMeteorShot;
            if (!miniNuke && !meteorShot && kind != kLancerShot && kind != kHeavyLancerShot) continue;
            if (memory.read<std::uint8_t>(moby + kMobyState) > (miniNuke ? 1 : 0)) continue;
            const auto slot = (moby - start) / kMobySize;
            if (adjustedShots[slot]) {
                live.set(slot);
                continue;
            }
            if (!(miniNuke ? nuke : meteorShot ? meteor : lancer) || !pointer(hand)) continue;
            const auto vars = memory.read<gaddr>(moby + kMobyVars);
            if (!pointer(vars)) continue;
            if (miniNuke) {
                if (memory.read<gaddr>(vars + kMiniNukeOwner) != hand) continue;
                scaleThrow(memory, vars, changes[kGravityBomb].distance);
                live.set(slot);
                continue;
            }
            if (memory.read<gaddr>(moby + kMobyOwner) != hand) continue;
            if (meteorShot) {
                if (memory.read<std::int16_t>(hand + kMobyClass) != kMeteorGunClass) continue;
                const auto scale = changes[kLavaGun].distance;
                for (const gaddr axis : {0u, 4u, 8u})
                    memory.write(vars + axis, memory.read<float>(vars + axis) * scale);
                live.set(slot);
                continue;
            }
            const int ticks = memory.read<int>(vars + kTraceTicks);
            if (ticks <= 0 || ticks > 240) continue;
            const float multiplier = changes[kLancer].distance;
            const int adjusted = std::max(1, static_cast<int>(std::lround(ticks * multiplier)));
            if (kind == kLancerShot) {
                const float range = memory.read<float>(vars + kTraceDistance);
                memory.write(vars + kTraceDistance, range * multiplier);
            }
            memory.write(vars + kTraceTicks, adjusted);
            memory.write(vars + kTraceStep, 1.0f / adjusted);
            live.set(slot);
        }
        adjustedShots = live;
    }

    void adjustProjectile(const openrac_weapon_shot& shot) const {
        if (shot.slot < 0 || shot.slot >= kMaxMobySlots || shot.item < 0
            || shot.item >= static_cast<int>(changes.size())) return;
        const float multiplier = changes[shot.item].distance;
        if (multiplier == 1.0f) return;
        const auto entry = std::find_if(projectiles.begin(), projectiles.end(), [&shot](const auto& p) {
            return p.item == shot.item && p.mobyClass == shot.oclass;
        });
        if (entry == projectiles.end()) return;

        const auto memory = mod.memory();
        const auto table = mod.relocate(layout.mobyTable);
        const auto start = memory.read<gaddr>(table);
        const auto end = memory.read<gaddr>(table + 8);
        const auto moby = start + shot.slot * kMobySize;
        if (!pointer(start) || moby >= end || memory.read<std::int16_t>(moby + kMobyClass) != shot.oclass
            || memory.read<std::uint8_t>(moby + kMobyState) >= 0x80) return;
        const auto vars = memory.read<gaddr>(moby + kMobyVars);
        if (!pointer(vars)) return;

        switch (entry->flight) {
            case Flight::Throw:
                scaleThrow(memory, vars, multiplier);
                break;
            case Flight::Decoy:
                scaleThrow(memory, vars + 0x10, multiplier);
                break;
            case Flight::Hoverbomb:
                for (const gaddr axis : {0u, 4u, 8u}) {
                    memory.write(vars + axis, memory.read<float>(vars + axis) * multiplier);
                    const auto cruise = vars + kHoverbombCruiseVelocity + axis;
                    memory.write(cruise, memory.read<float>(cruise) * multiplier);
                }
                break;
            case Flight::Seeker: {
                const auto ticks = memory.read<std::int16_t>(vars + kSeekerTicks);
                if (ticks > 0 && ticks <= 1000) {
                    const auto adjusted = static_cast<std::int16_t>(std::max(1L, std::lround(ticks * multiplier)));
                    memory.write(vars + kSeekerTicks, adjusted);
                    memory.write(vars + kSeekerStep, memory.read<float>(vars + kSeekerStep) / multiplier);
                }
                break;
            }
            case Flight::Rocket:
                // The homing update uses a scalar step and enforces its own outer limit.
                memory.write(vars + kRocketSpeed, memory.read<float>(vars + kRocketSpeed) * multiplier);
                break;
        }
    }

    void restoreRecords(openrac::Memory memory) {
        for (const auto& change : appliedRecords) {
            if (memory.read<float>(change.address) == change.applied) memory.write(change.address, change.base);
        }
        appliedRecords.clear();
    }

    void updateRecords(openrac::Memory memory, gaddr table) {
        restoreRecords(memory);
        for (const auto& weapon : weapons) {
            const auto multiplier = changes[weapon.item].damage;
            const auto distance = std::find(recordDistanceWeapons.begin(), recordDistanceWeapons.end(), weapon.item)
                != recordDistanceWeapons.end() ? changes[weapon.item].distance : 1.0f;
            const bool noDelay = noDelayFor(weapon.item);
            if (multiplier == 1.0f && distance == 1.0f && !noDelay) continue;
            int version = weapon.item;
            for (int step = 0; step < (weapon.item == kWrench ? 6 : 4); ++step) {
                const auto address = table + kRecordSize * version;
                for (const gaddr offset : {kPrimaryDamage, kSecondaryDamage, kProjectileSpeed, kFireRate}) {
                    float scale = multiplier;
                    if (offset == kSecondaryDamage && !weapon.secondaryDamage) continue;
                    if (offset == kProjectileSpeed) scale = distance;
                    if (offset == kFireRate && !noDelay) continue;
                    if (offset != kFireRate && scale == 1.0f) continue;
                    const float base = memory.read<float>(address + offset);
                    if (!std::isfinite(base) || base <= 0.0f) continue;
                    // The engine advances once per tick. Rates above that have the
                    // same effect and can overflow some weapons' converted timers.
                    const float value = offset == kFireRate ? 60.0f : base * scale;
                    memory.write(address + offset, value);
                    appliedRecords.push_back({address + offset, base, value});
                }
                version = memory.read<std::uint16_t>(address + kNextVersion);
                if (version <= 0 || version > kMaxRecord) break;
            }
        }
        recordsDirty = false;
    }

    void restorePlasmaTiming(openrac::Memory memory) {
        if (plasmaCharge.address && memory.read<float>(plasmaCharge.address) == plasmaCharge.applied)
            memory.write(plasmaCharge.address, plasmaCharge.base);
        plasmaCharge = {};
        if (plasmaCountBias) {
            // The game increments for a spawn and decrements on cleanup.
            // Remove just our bias so both of those changes are retained.
            const int count = memory.read<int>(plasmaCountBias);
            if (count > 0) memory.write(plasmaCountBias, count - 1);
            plasmaCountBias = 0;
        }
    }

    void clearPlasmaStormDelay(openrac::Memory memory, gaddr vars) {
        if (mod.version() != "ntsc2") return;
        const auto charge = mod.relocate_level(1, kStormChargeStep);
        const auto count = mod.relocate_level(1, kStormEffectCount);
        if (!pointer(charge) || !pointer(count) || charge == count ||
            memory.read<float>(charge) != .1f || memory.read<float>(charge + 4) != .01f ||
            memory.read<float>(charge + 8) != .1f || memory.read<float>(charge + 16) != 1.0f) return;

        const float cooldown = memory.read<float>(vars);
        if (std::isfinite(cooldown) && cooldown > 0.0f && cooldown <= 2.0f)
            memory.write(vars, 0.0f);
        // The native re-fire path carries the previous charge forward. Reset
        // the completed charge so sustained fire cannot accumulate it.
        const float previousCharge = memory.read<float>(vars + 0xC);
        if (std::isfinite(previousCharge) && previousCharge > 1.0f) memory.write(vars + 0xC, .1f);
        // Complete the charge within the same native update that spends ammo.
        plasmaCharge = {charge, .1f, 1.0f};
        memory.write(charge, plasmaCharge.applied);
        // The native firing gate checks equality with 2. Skip only that
        // comparison value, leaving the real count for subsequent ticks.
        if (memory.read<int>(count) == 2) {
            memory.write(count, 3);
            plasmaCountBias = count;
        }
    }

    void clearShotDelay(openrac::Memory memory, gaddr table) {
        const int item = memory.read<int>(layout.hero + kHeldItem);
        if (!noDelayFor(item) || memory.read<std::uint8_t>(layout.hero + kVehicle) != 0) return;
        const auto hand = memory.read<gaddr>(layout.hero + kHeldMoby);
        if (!pointer(hand)) return;
        const auto action = memory.read<int>(layout.hero + kHeroAction);
        const auto timer = layout.hero + kGroundFireTimer;
        if ((action == 29 || (item == kTeslaClaw && action == 1)) && memory.read<int>(timer) > 1) {
            memory.write(timer, 1);
        }

        const int record = memory.read<std::uint8_t>(layout.equipped + item);
        const auto handClass = memory.read<std::int16_t>(hand + kMobyClass);
        if (record > kMaxRecord || handClass != memory.read<int>(table + record * kRecordSize + kModelClass)) return;
        const auto state = memory.read<std::uint8_t>(hand + kMobyState);
        const auto vars = memory.read<gaddr>(hand + kMobyVars);
        if (!pointer(vars)) return;
        const auto clampShort = [&](gaddr address) {
            if (memory.read<std::int16_t>(address) > 1) memory.write<std::int16_t>(address, 1);
        };
        if (item == kPlasmaCoil && handClass == kPlasmaStormClass && state == 1) {
            clearPlasmaStormDelay(memory, vars);
        } else if (item == kBlitzGun) {
            if (state == 2 || state == 3) clampShort(vars + 6);
            if (state == 6) {
                clampShort(vars + 4);
                clampShort(vars + 8);
                clampShort(vars + 10);
            }
        } else if (item == kMiniturret && (state == 2 || state == 3)) {
            if (memory.read<int>(vars + 0x20) > 1) memory.write(vars + 0x20, 1);
        } else if (item == kTeslaClaw && state == 1) {
            if (memory.read<int>(vars + 0x2C) > 1) memory.write(vars + 0x2C, 1);
        } else if (item == kWalloper && action == kWalloperPunch
                   && memory.read<int>(layout.hero + kActionFrame) >= 12) {
            // Let the melee hit run before skipping recovery. The action's own
            // transition releases Ratchet, allowing another normal press.
            memory.write(layout.hero + kActionAnimBusy, 0);
            memory.write(layout.hero + kActionAnimFrame, 21.0f);
        }
    }

    void scaleExperience(openrac::Memory memory) {
        for (const auto& weapon : weapons) {
            if (!weapon.earnsXp) continue;
            const auto address = layout.experience + 4 * weapon.item;
            int current = memory.read<int>(address);
            const int previous = previousXp[weapon.item];
            const double multiplier = changes[weapon.item].xp;
            if (experienceReady && multiplier > 1.0 && current > previous && previous >= 0
                && memory.read<std::uint8_t>(layout.owned + weapon.item)) {
                const auto gain = std::llround((static_cast<double>(current) - previous) * multiplier);
                current = static_cast<int>(std::min<std::int64_t>(
                    previous + gain, std::numeric_limits<int>::max()));
                memory.write(address, current);
            }
            previousXp[weapon.item] = current;
        }
        experienceReady = true;
    }


    void clearModel() {
#if OPENRAC_MOD_API_MINOR >= 33
        if (held.slot >= 0) mod.moby_model_clear(held.slot);
#endif
        held = {};
    }

    void updateVisual(openrac::Memory memory, gaddr table) {
#if OPENRAC_MOD_API_MINOR >= 33
        if (!mod.has_moby_models()) return;
        const auto source = memory.read<gaddr>(layout.hero + kHeldMoby);
        const int nativeClass = pointer(source) ? memory.read<std::int16_t>(source + kMobyClass) : -1;
        const int item = nativeClass == 71 ? kWrench : memory.read<int>(layout.hero + kHeldItem);
        int model = -1;
        if (item > 0 && item < static_cast<int>(changes.size()) && pointer(source)
            && memory.read<std::uint8_t>(source + 0x20) < 0x80
            && memory.read<std::uint8_t>(layout.hero + kVehicle) == 0) {
            const auto setting = changes[item].appearance;
            auto record = table + kRecordSize * item;
            if (setting == Appearance::Upgraded) {
                const int next = memory.read<std::uint16_t>(record + kNextVersion);
                if (next > 0 && next <= kMaxRecord) record = table + kRecordSize * next;
            }
            if (item == kWrench) model = wrenchModel;
            else if (setting != Appearance::Game) model = memory.read<int>(record + kModelClass);
        }
        if (model <= 0 || (item != kWrench && model == nativeClass)) {
            clearModel();
            retryDelay = 0;
            return;
        }
        const auto uid = memory.read<std::uint16_t>(source + kMobyUid);
        if (held.address == source && held.uid == uid && held.model == model && held.slot >= 0) {
            // Pause can discard a renderer override while leaving the game's
            // weapon, slot and UID in place.
            if (mod.moby_model_slot(held.slot, held.mesh, held.transform.data()) == OPENRAC_HOOK_OK) return;
            held.slot = -1;
        }
        if (held.address != source || held.uid != uid || held.model != model) {
            clearModel();
            held = {source, uid, static_cast<std::int16_t>(model), -1};
            retryDelay = 0;
        }
        if (retryDelay > 0) {
            --retryDelay;
            return;
        }
        retryDelay = 60;

        const auto* scale = std::find_if(std::begin(modelScales), std::end(modelScales),
            [model](const ModelScale& entry) { return entry.model == model; });
        const float activeScale = memory.read<float>(source + kMobyScale);
        const int slot = mod.moby_slot_of(source);
        if (scale == std::end(modelScales) || !std::isfinite(activeScale) || activeScale <= 0 || slot < 0) return;
        const std::string className = std::to_string(model);
        const int mesh = mod.model_create("held-models/" + className + "/mobys/moby_" + className + ".glb");
        if (mesh < 0) return;

        // The renderer applies the equipped moby's scale. Compensate for the model that replaces it.
        const float ratio = scale->scale / activeScale;
        held.transform = {ratio, 0, 0, 0, 0, ratio, 0, 0, 0, 0, ratio, 0, 0, 0, 0, 1};
        if (mod.moby_model_slot(slot, mesh, held.transform.data()) == OPENRAC_HOOK_OK) {
            held.slot = slot;
            held.mesh = mesh;
        }
#else
        (void)memory;
        (void)table;
#endif
    }

    void frame() {
        const auto play = mod.play_status();
        const auto memory = mod.memory();
        if (play.loads != load || play.level != level) {
            load = play.loads;
            level = play.level;
            experienceReady = false;
            recordsDirty = true;
            appliedRecords.clear();
            adjustedShots.reset();
            walloperAttacker = 0;
            nativeRange.clear();
            teslaLock = {};
            plasmaCharge = {};
            plasmaCountBias = 0;
            rangeDirty = true;
            held = {};
            retryDelay = 0;
        } else {
            restorePlasmaTiming(memory);
        }
        if (play.phase != OPENRAC_PLAY_PLAYING) {
            experienceReady = false;
            return;
        }
        if (mod.version() == "ntsc2" && memory.read<int>(layout.hero + kHeroAction) == kWalloperPunch
            && memory.read<int>(layout.hero + kHeldItem) == kWalloper) {
            walloperAttacker = memory.read<gaddr>(layout.hero + kHeroMoby);
        }
        const auto table = mod.relocate(layout.records);
        if (!pointer(table)) return;
        if (recordsDirty) updateRecords(memory, table);
        specialRanges(memory);
        clearShotDelay(memory, table);
        adjustUnreportedShots(memory);
        scaleExperience(memory);
        updateVisual(memory, table);
    }
};

// The "Weapon Tweaks" tab of OpenRAC's menu: one row per setting of the manifest, a card per weapon.
struct WeaponMenu {
    openrac::Mod& mod;
    std::shared_ptr<Tweaks> tweaks;
    std::array<int, kMenuRows.size()> shown{};
    bool dirty = true;

    static int steps(const MenuRow& row) {
        return static_cast<int>(std::lround((row.max - row.min) / row.step)) + 1;
    }

    static int choiceCount(const MenuRow& row) {
        int count = 0;
        while (count < kMenuMaxChoices && row.values[count] != nullptr) ++count;
        return count;
    }

    static double numberAt(const MenuRow& row, int index) {
        return std::round((row.min + index * row.step) * 10000.0) / 10000.0;
    }

    int current(const MenuRow& row) const {
        switch (row.kind) {
            case MenuKind::Switch: return mod.setting<bool>(row.key) ? 1 : 0;
            case MenuKind::Number: {
                const double value = mod.setting<double>(row.key);
                if (!std::isfinite(value)) return 0;
                return std::clamp(static_cast<int>(std::lround((value - row.min) / row.step)), 0, steps(row) - 1);
            }
            case MenuKind::Choice: {
                const auto value = mod.setting<std::string>(row.key);
                for (int i = 0; i < choiceCount(row); ++i) {
                    if (value == row.values[i]) return i;
                }
                return 0;
            }
        }
        return 0;
    }

    void show(std::uint32_t action, const MenuRow& row, int index) {
        if (row.kind == MenuKind::Switch) {
            mod.menu_switch(action, index != 0);
            return;
        }
        std::vector<std::string> text;
        if (row.kind == MenuKind::Number) {
            for (int i = 0; i < steps(row); ++i) {
                char value[32];
                std::snprintf(value, sizeof value, "x%g", numberAt(row, i));
                text.emplace_back(value);
            }
        } else {
            for (int i = 0; i < choiceCount(row); ++i) text.emplace_back(row.names[i]);
        }
        std::vector<const char*> values;
        for (const auto& entry : text) values.push_back(entry.c_str());
        mod.menu_choice(action, values.data(), static_cast<std::uint32_t>(values.size()),
                        static_cast<std::uint32_t>(index));
    }

    // Makes the rows show the settings as they are now: the launcher may have changed them.
    void sync() {
        if (!dirty) return;
        dirty = false;
        for (std::size_t i = 0; i < kMenuRows.size(); ++i) {
            const int index = current(kMenuRows[i]);
            if (shown[i] != index) show(static_cast<std::uint32_t>(i + 1), kMenuRows[i], index);
            shown[i] = index;
        }
    }

    // Takes what the player changed in the tab, at the tick boundary after the menu closed.
    void tick() {
        bool changed = false;
        std::uint32_t action;
        while ((action = mod.api().take_developer_menu_action(mod.handle())) != 0) {
            if (action == 0 || action > kMenuRows.size()) continue;
            const auto& row = kMenuRows[action - 1];
            const int value = mod.menu_value(action);
            if (value < 0) continue;
            switch (row.kind) {
                case MenuKind::Switch: mod.set_setting(row.key, value != 0); break;
                case MenuKind::Number:
                    if (value < steps(row)) mod.set_setting(row.key, numberAt(row, value));
                    break;
                case MenuKind::Choice:
                    if (value < choiceCount(row)) mod.set_setting(row.key, std::string(row.values[value]));
                    break;
            }
            changed = true;
        }
        if (changed) {
            tweaks->readSettings();
            dirty = true;
        }
        sync();
    }

    bool install() {
        if (!mod.has_menu_switches() || mod.api().developer_menu == nullptr) return false;
        std::vector<openrac_developer_menu_item> items;
        for (std::size_t i = 0; i < kMenuRows.size(); ++i) {
            items.push_back({kMenuRows[i].label, nullptr, static_cast<std::uint32_t>(i + 1), kMenuRows[i].group});
        }
        if (mod.api().developer_menu(mod.handle(), "Weapon Tweaks", items.data(),
                                     static_cast<std::uint32_t>(items.size())) != OPENRAC_HOOK_OK) {
            mod.info("The Weapon Tweaks tab could not be added to OpenRAC's menu.");
            return false;
        }
        shown.fill(-2);
        sync();
        return true;
    }
};

void load(openrac::Mod& mod) {
    if (mod.game() != "rac2" || !mod.has_play()) throw openrac::Error("Going Commando play API required");
    auto tweaks = std::make_shared<Tweaks>(mod, layoutFor(mod.version()));
    tweaks->readSettings();
    auto menu = std::make_shared<WeaponMenu>(WeaponMenu{mod, tweaks});
    if (menu->install()) mod.on_tick_boundary([menu](std::uint32_t) { menu->tick(); });
    using openrac::rac2::Moby_RecordDeath;
    if (mod.version() == "ntsc2" && mod.hook_entry<Moby_RecordDeath>()) {
        mod.hook<Moby_RecordDeath>([tweaks](auto original, gaddr victim, int flags, int arg) {
            tweaks->creditWalloperKill(victim);
            tweaks->creditSheepKill(victim);
            original(victim, flags, arg);
        });
    }
    if (!mod.on_weapon_fire([](void* user, const openrac_weapon_shot* shot) {
            if (shot && shot->size >= sizeof(*shot)) static_cast<Tweaks*>(user)->adjustProjectile(*shot);
        }, tweaks.get())) {
        mod.info("Projectile distance requires Going Commando's weapon shot callbacks.");
    }
    mod.on_settings([tweaks, menu] {
        tweaks->readSettings();
        menu->dirty = true;
    });
    mod.on_frame([tweaks] { tweaks->frame(); });
}

} // namespace

OPENRAC_MOD_CPP("going-commando-weapon-tweaks", "1.2.16", load)
