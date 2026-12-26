// Fight Club — a ViceHook plugin for GTA VI story mode (Xbox build 1.0.2.1
// under the larp / KittyGasm / VODKA layer).
//
// Embedded Fight Club venues (map marker + invincible booker + fighter spawn
// point): walk up to the booker at a venue and press F to enter the tier
// ladder. You wager pocket cash on the line, fight randomized multi-fighter
// waves (scaling with tier, with randomized stats and occasional melee weapons
// at higher tiers) restricted to fists on your side, and win your stake back
// plus the tier prize to advance a tier. Losing resets the venue to Tier 1.
//
// The money is real: wagers and payouts use a port of Kerosene's wallet
// (MIT, ACDevkit and the Kerosene contributors; the payment method inside is
// worldsmith's, GPL-3.0-or-later) — the game's own inventory transaction,
// signature-checked and fault-guarded.
//
// Combat attribute & float IDs are GTA VI build 1.0.2.1 (1794606036) values
// from Kerosene's verified BehaviourFlags / CombatFloats tables.
//
// Everything logs to ViceHook.log (logLine) so any issue is traceable.

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <string>
#include "main.h"
#include "natives.h"

static HMODULE g_self = nullptr;   // this plugin's module (state/session file paths)

// Pull in the ScriptHookV-style natives we call.
using PLAYER::GET_PLAYER_PED;
using PLAYER::GET_PLAYER_TARGET_ENTITY;
using PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT;
using PLAYER::GET_PLAYER_INTERACTION_TARGET_ENTITY;
using PLAYER::CLEAR_PLAYER_WANTED_LEVEL;
using PLAYER::GET_MAX_WANTED_LEVEL;
using PLAYER::SET_MAX_WANTED_LEVEL;
using PLAYER::SET_POLICE_IGNORE_PLAYER;
using PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL;
using LAW::_SET_PED_LAW_BEHAVIOUR;
using PED::IS_PED_A_PLAYER;
using PED::IS_PED_HUMAN;
using PED::IS_PED_IN_ANY_VEHICLE;
using PED::IS_PED_IN_COMBAT;
using PED::IS_PED_FLEEING;
using PED::WAS_PED_KNOCKED_OUT;
using PED::WAS_PED_KILLED_BY_TAKEDOWN;
using PED::IS_PED_RAGDOLL;
using PED::SET_COMBAT_FLOAT;
using PED::SET_PED_FLEE_ATTRIBUTES;
using PED::SET_PED_COMBAT_ATTRIBUTES;
using PED::SET_PED_COMBAT_MOVEMENT;
using PED::SET_PED_COMBAT_RANGE;
using PED::SET_PED_COMBAT_ABILITY;
using PED::SET_PED_TARGET_LOSS_RESPONSE;
using PED::GET_PED_MAX_HEALTH;
using PED::SET_PED_KEEP_TASK;
using PED::SET_PED_CONFIG_FLAG;
using PED::SET_PED_CAN_BE_TARGETED_WHEN_INJURED;
using PED::SET_PED_CAN_RAGDOLL;
using PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT;
using PED::REGISTER_TARGET;
using PED::DELETE_PED;
using PED::SET_PED_ACCURACY;
using PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS;
using PED::SET_PED_MAX_HEALTH;
using PED::GET_PED_RELATIONSHIP_GROUP_HASH;
using PED::GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH;
using PED::SET_PED_RELATIONSHIP_GROUP_HASH;
using PED::SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH;
using PED::SET_CREATE_RANDOM_COPS;
using PED::SET_RELATIONSHIP_BETWEEN_GROUPS;
using ENTITY::DOES_ENTITY_EXIST;
using ENTITY::IS_ENTITY_A_PED;
using ENTITY::IS_ENTITY_DEAD;
using ENTITY::DELETE_ENTITY;
using ENTITY::GET_ENTITY_HEALTH;
using ENTITY::SET_ENTITY_CAN_BE_DAMAGED;
using ENTITY::SET_ENTITY_AS_MISSION_ENTITY;
using ENTITY::GET_ENTITY_COORDS;
using ENTITY::GET_ENTITY_HEADING;
using ENTITY::SET_ENTITY_HEADING;
using ENTITY::SET_ENTITY_HEALTH;
using ENTITY::SET_ENTITY_VISIBLE;
using ENTITY::SET_ENTITY_INVINCIBLE;
using ENTITY::FREEZE_ENTITY_POSITION;
using ENTITY::PLACE_ENTITY_ON_GROUND_PROPERLY;
using ENTITY::IS_ENTITY_IN_AIR;
using ENTITY::GET_ENTITY_SPEED;
using MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD;
using CAM::SHAKE_GAMEPLAY_CAM;
using PAD::SET_CONTROL_SHAKE;
using WEAPON::IS_PED_ARMED;
using WEAPON::IS_WEAPON_MELEE_WEAPON;
using WEAPON::GET_CURRENT_PED_WEAPON;
using WEAPON::SET_CURRENT_PED_WEAPON;
using WEAPON::MAKE_PED_DROP_WEAPON;
using TASK::IS_PED_GETTING_UP;
using TASK::TASK_COMBAT_PED;
using TASK::TASK_STAND_STILL;
using TASK::TASK_TURN_PED_TO_FACE_ENTITY;
using TASK::CLEAR_PED_TASKS_IMMEDIATELY;
using MAP::BLIP_ADD_FOR_COORDS;
using MAP::_BLIP_ADD_STYLE;
using _UNNAMED::_0xDDBB343E2839E45E;
using HUD::DOES_BLIP_EXIST;
using HUD::REMOVE_BLIP;
using HUD::SET_BLIP_SPRITE;
using HUD::SET_BLIP_SCALE;
using INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED;
using INVENTORY::_INVENTORY_GET_INVENTORY_ITEM_COUNT_WITH_ITEMID;

static constexpr uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (size_t i = 0; s[i] != '\0'; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c + ('a' - 'A'));
        h += c;
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}
static_assert(joaat("currency_cash") == 0x7C407083u, "joaat currency_cash");
static_assert(joaat("blip_style_objective") == 0x1857A152u, "joaat blip_style_objective");

// ============================================================================
// The wallet — ported from Kerosene's src/wallet.cpp (MIT; the payment
// method is worldsmith's, GPL-3.0-or-later). Only the wallet bucket is
// kept: read the carried cash, add to it, or set it to a value. The guards,
// byte-signature checks and HUD bookkeeping are Kerosene's, unchanged.
// ============================================================================
namespace wallet {

enum class Result { Ok, Unsupported, NoPlayer, NotReady, NoCashItem, Invalid, AtLimit, Faulted, NoOwnWallet, Refused, Unconfirmed };

const char* text(Result r) {
    switch (r) {
        case Result::Ok:          return "ok";
        case Result::Unsupported: return "not available on this game build";
        case Result::NoPlayer:    return "no player character right now";
        case Result::NotReady:    return "the inventory isn't ready yet";
        case Result::NoCashItem:  return "no cash item in your wallet (it's empty at $0)";
        case Result::Invalid:     return "that amount can't be applied (it has to leave at least $1)";
        case Result::AtLimit:     return "already full (the wallet holds at most $20,000)";
        case Result::Faulted:     return "the game code faulted; cash editing is off until you restart";
        case Result::NoOwnWallet: return "this character has no wallet of its own";
        case Result::Refused:     return "the game didn't take the payment";
        case Result::Unconfirmed: return "the game took the payment, but the balance didn't go up in time";
    }
    return "?";
}

constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint32_t kMoneyItem = 0x7C407083u;      // joaat("currency_cash"): the item's type
constexpr uint32_t kBucketHash = 0x96F2DE61u;     // wallet (VISE's PATHSET_PLAYER_CURRENCY)
constexpr uint64_t kQtyOff = 0x18, kDefOff = 0x38, kDefHashOff = 0x08;
constexpr uint64_t kCashRva = 0x00B7C9E0;         // int64 (): the carried cash
constexpr uint64_t kBankRva = 0x00B7C910, kStashRva = 0x00B7C990, kTotalRva = 0x00B7CA30;
constexpr uint64_t kReadyRva = 0x00129270;
constexpr uint64_t kCurrencyDefRva = 0x03338D40;
constexpr uint64_t kForEachRva = 0x02EB7360;
constexpr uint64_t kItemLookupRva = 0x02EB6CA0;
constexpr uint64_t kCopy16Rva = 0x008D04C0, kNoopRva = 0x00004380;
constexpr uint64_t kHudRva = 0x00B7CA60;
constexpr uint64_t kInfoRva = 0x0AB56E38;
constexpr uint64_t kPedHandleOff = 0x9C;
constexpr uint64_t kEntityFromHandleRva = 0x050AB0D0;
constexpr int64_t kWalletCap = 20000;
constexpr int64_t kMaxCash = 2000000000LL;

// Worldsmith's real inventory payment transaction (ported from Kerosene src/wallet.cpp):
// credits the active character's own inventory via the game's transaction engine,
// which forces the live HUD cash counter to redraw immediately and works even from $0.
constexpr uint64_t kPedEntityRva = 0x0526E340;      // entity* (const 16-byte ped ref*)
constexpr uint64_t kInventoryCashRva = 0x00B7CA10;  // int64 (inventory*)
constexpr uint64_t kPayRva = 0x011FC930;            // void (query*, uint32* tx, uint32 item, int64 amount, uint32 reason, const uint8* flags)
constexpr uint64_t kNoTransactionRva = 0x0AB3CD80;  // uint32: "none" transaction id
constexpr uint64_t kQueryOff = 0x198;               // inventory -> transaction query
constexpr uint32_t kPayReason = 0xBC9403C8u;        // cash credit reason

struct Sig { uint32_t rva; uint8_t b[12]; };
const Sig kSigs[] = {
    {uint32_t(kHudRva), {0x48, 0x83, 0xEC, 0x48, 0x48, 0x8D, 0x44, 0x24, 0x40, 0x4C, 0x8D, 0x5C}},
    {uint32_t(kBankRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x1D, 0xA5, 0xFD, 0x09, 0x48}},
    {uint32_t(kStashRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x9D, 0xA4, 0xFD, 0x09, 0x48}},
    {uint32_t(kCashRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x4D, 0xA4, 0xFD, 0x09, 0x48}},
    {uint32_t(kTotalRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0xFD, 0xA3, 0xFD, 0x09, 0x48}},
    {uint32_t(kReadyRva), {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A, 0x89, 0xCA, 0x48, 0x89}},
    {uint32_t(kCurrencyDefRva), {0x56, 0x48, 0x8B, 0x05, 0x58, 0xE8, 0x87, 0x07, 0x48, 0x85, 0xC0, 0x74}},
    {uint32_t(kForEachRva), {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00}},
    {uint32_t(kItemLookupRva), {0x56, 0x57, 0x66, 0x85, 0xD2, 0x74, 0x6D, 0x0F, 0xB7, 0xD2, 0xC1, 0xE2}},
    {uint32_t(kCopy16Rva), {0x48, 0x85, 0xC9, 0x74, 0x08, 0xC5, 0xF8, 0x10, 0x02, 0xC5, 0xF8, 0x11}},
    {uint32_t(kNoopRva), {0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
    {uint32_t(kEntityFromHandleRva), {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0}},
};

const Sig kPaySigs[] = {
    {uint32_t(kPedEntityRva), {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB, 0x48, 0x85}},
    {uint32_t(kInventoryCashRva), {0x48, 0x85, 0xC9, 0x74, 0x10, 0xBA, 0x83, 0x70, 0x40, 0x7C, 0x41, 0xB8}},
    {uint32_t(kPayRva), {0x4D, 0x85, 0xC9, 0x0F, 0x8F, 0xA7, 0x7E, 0xCC, 0x01, 0x8B, 0x05, 0x41}},
};

using PedEntityFn = uint64_t(__fastcall*)(const Ped* ref);
using InventoryCashFn = int64_t(__fastcall*)(uint64_t inventory);
using PayFn = void(__fastcall*)(uint64_t query, uint32_t* transaction, uint32_t item, int64_t amount, uint32_t reason, const uint8_t* flags);

struct Purse {
    uint64_t inventory = 0, storage = 0, query = 0;
    uint32_t id = 0;
};

using BalanceFn = int64_t(__fastcall*)();
using ReadyFn = uint32_t(__fastcall*)(uint32_t id, uint64_t storage);
using CurrencyDefFn = void*(__fastcall*)(uint32_t hash);
using ForEachFn = void(__fastcall*)(uint64_t owner, void* definition, void* callback);
using ItemLookupFn = uint64_t(__fastcall*)(uint64_t items, uint16_t count, uint32_t type, uint32_t variant);
using HudFn = void(__fastcall*)(int64_t total, int64_t cash, int64_t stash, int64_t bank);
using EntityFn = uint64_t(__fastcall*)(uint32_t handle);

struct alignas(16) Callback {
    void* payload[10];
    void* invoke;
    void* copy;
    void* destroy;
};
static_assert(offsetof(Callback, invoke) == 0x50, "callback layout");
static_assert(offsetof(Callback, destroy) == 0x60, "callback layout");

struct Scan {
    ItemLookupFn lookup;
    uint32_t count;
    uint64_t items[8];
};

uint64_t g_base = 0;
int g_state = 0;
int g_payState = 0;
bool g_faulted = false;
std::string g_why;

void vlog(const char* fmt, ...) {
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    char prefixed[420];
    snprintf(prefixed, sizeof prefixed, "wallet: %s", line);
    logLine(prefixed);
}

bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE))
            return false;
    return true;
}
bool writable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            !(mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return false;
    return true;
}
bool peek(uint64_t p, void* out, size_t n) {
    if (!readable(p, n)) return false;
    memcpy(out, reinterpret_cast<const void*>(p), n);
    return true;
}

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<uint64_t>(getGameBase());
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !peek(g_base + 0x3C, &pe, 4) || pe < 0x40 || pe > 0x1000 || !peek(g_base + pe + 8, &stamp, 4) ||
        !peek(g_base + pe + 0x18 + 0x38, &size, 4)) {
        g_why = "the game image can't be read";
        return false;
    }
    if (stamp != 1794606036u || size != kImageSize) {
        g_why = "needs game build 1.0.2.1";
        return false;
    }
    for (const Sig& s : kSigs) {
        uint8_t now[12] = {};
        if (!peek(g_base + s.rva, now, 12) || memcmp(now, s.b, 12) != 0) {
            char line[128];
            snprintf(line, sizeof line, "locked: the bytes at RVA %08X don't match", s.rva);
            g_why = line;
            vlog("%s", line);
            return false;
        }
    }
    g_state = 1;
    vlog("bound (image %llX)", static_cast<unsigned long long>(g_base));
    return true;
}

bool guardedBalance(uint64_t rva, int64_t* out) {
    __try {
        *out = reinterpret_cast<BalanceFn>(g_base + rva)();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guardedHud(int64_t total, int64_t cash, int64_t stash, int64_t bank) {
    __try {
        reinterpret_cast<HudFn>(g_base + kHudRva)(total, cash, stash, bank);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guardedPed(uint64_t* out) {
    *out = 0;
    __try {
        const uint64_t info = *reinterpret_cast<const uint64_t*>(g_base + kInfoRva);
        if (!info) return false;
        const uint32_t handle = *reinterpret_cast<const uint32_t*>(info + kPedHandleOff);
        if (!handle) return false;
        *out = reinterpret_cast<EntityFn>(g_base + kEntityFromHandleRva)(handle);
        return *out != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = 0;
        return false;
    }
}
uint32_t __fastcall collectItem(void* payload, uint64_t element, uint32_t variant) {
    Scan* scan = *static_cast<Scan**>(payload);
    const uint64_t list = *reinterpret_cast<const uint64_t*>(element + 0x08);
    const uint16_t count = *reinterpret_cast<const uint16_t*>(element + 0x10);
    const uint64_t item = scan->lookup(list, count, kMoneyItem, variant);
    if (item && scan->count < 8) scan->items[scan->count++] = item;
    return 1;
}
int guardedCollect(uint64_t ped, Scan* scan) {
    __try {
        const uint32_t id = *reinterpret_cast<const uint32_t*>(ped + 0x0C);
        const uint64_t storage = *reinterpret_cast<const uint64_t*>(ped + 0x10);
        if (!reinterpret_cast<ReadyFn>(g_base + kReadyRva)(id, storage)) return 1;
        void* def = reinterpret_cast<CurrencyDefFn>(g_base + kCurrencyDefRva)(kBucketHash);
        if (!def) return 2;
        Callback cb{};
        cb.payload[0] = scan;
        cb.invoke = reinterpret_cast<void*>(&collectItem);
        cb.copy = reinterpret_cast<void*>(g_base + kCopy16Rva);
        cb.destroy = reinterpret_cast<void*>(g_base + kNoopRva);
        reinterpret_cast<ForEachFn>(g_base + kForEachRva)(ped, def, &cb);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}
bool guardedWrite64(uint64_t address, int64_t value) {
    __try {
        *reinterpret_cast<volatile int64_t*>(address) = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

Result faulted(const char* where);

bool guardedPurse(const Ped& who, Purse* out) {
    *out = Purse{};
    alignas(16) const Ped ref = who;
    __try {
        const uint64_t entity = reinterpret_cast<PedEntityFn>(g_base + kPedEntityRva)(&ref);
        if (!entity) return true;
        const uint32_t handle = *reinterpret_cast<const uint32_t*>(entity + kPedHandleOff);
        if (!handle) return true;
        const uint64_t inv = reinterpret_cast<EntityFn>(g_base + kEntityFromHandleRva)(handle);
        if (!inv) return true;
        out->inventory = inv;
        out->id = *reinterpret_cast<const uint32_t*>(inv + 0x0C);
        out->storage = *reinterpret_cast<const uint64_t*>(inv + 0x10);
        out->query = *reinterpret_cast<const uint64_t*>(inv + kQueryOff);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = Purse{};
        return false;
    }
}

bool guardedInventoryCash(uint64_t inventory, int64_t* out) {
    __try {
        *out = reinterpret_cast<InventoryCashFn>(g_base + kInventoryCashRva)(inventory);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int guardedPay(const Purse& p, int64_t amount) {
    __try {
        if (!reinterpret_cast<ReadyFn>(g_base + kReadyRva)(p.id, p.storage)) return 1;
        const uint32_t none = *reinterpret_cast<const uint32_t*>(g_base + kNoTransactionRva);
        uint32_t transaction = none;
        const uint8_t flags = 0;
        reinterpret_cast<PayFn>(g_base + kPayRva)(p.query, &transaction, kMoneyItem, amount, kPayReason, &flags);
        return transaction != none ? 0 : 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}

bool creditSupported() {
    if (g_faulted || !check()) return false;
    if (!g_payState) {
        g_payState = 1;
        for (const Sig& s : kPaySigs) {
            uint8_t now[12] = {};
            if (!peek(g_base + s.rva, now, 12) || memcmp(now, s.b, 12) != 0) {
                vlog("real payment tx disabled: RVA %08X mismatch", s.rva);
                g_payState = -1;
                break;
            }
        }
        if (g_payState > 0) vlog("real payment transaction bound (kPayRva)");
    }
    return g_payState > 0;
}

Result cashOf(const Ped& who, int64_t* cash) {
    if (g_faulted) return Result::Faulted;
    if (!creditSupported()) return Result::Unsupported;
    if (!who.valid() || !DOES_ENTITY_EXIST(who)) return Result::NoPlayer;
    Purse p;
    if (!guardedPurse(who, &p)) return faulted("finding character inventory");
    if (!p.inventory || !readable(p.query, 8)) return Result::NoOwnWallet;
    int64_t v = 0;
    if (!guardedInventoryCash(p.inventory, &v)) return faulted("character cash getter");
    if (v < 0 || v > kMaxCash) return Result::Invalid;
    if (cash) *cash = v;
    return Result::Ok;
}

// Credits `amount` to `who` via GTA VI's real inventory transaction (redraws HUD live).
Result credit(const Ped& who, int64_t amount, int64_t* beforeOut, int64_t* afterOut) {
    if (g_faulted) return Result::Faulted;
    if (!creditSupported()) return Result::Unsupported;
    if (amount < 1) return Result::Invalid;
    if (!who.valid() || !DOES_ENTITY_EXIST(who)) return Result::NoPlayer;
    Purse p;
    if (!guardedPurse(who, &p)) return faulted("finding character inventory");
    if (!p.inventory || !readable(p.query, 8)) return Result::NoOwnWallet;
    int64_t before = 0;
    if (!guardedInventoryCash(p.inventory, &before)) return faulted("character cash getter");
    if (before < 0 || before > kMaxCash) return Result::Invalid;
    if (beforeOut) *beforeOut = before;
    if (afterOut) *afterOut = before;
    if (before >= kWalletCap) return Result::AtLimit;
    const int64_t capRoom = kWalletCap - before;
    const int64_t pay = amount < capRoom ? amount : capRoom;
    const int paid = guardedPay(p, pay);
    if (paid == 3) return faulted("the payment call");
    if (paid == 1) return Result::NotReady;
    if (paid == 2) return Result::Refused;
    for (int i = 0; i < 15; ++i) {
        WAIT(100);
        Purse nowP;
        int64_t v = 0;
        if (!guardedPurse(who, &nowP) || nowP.inventory != p.inventory) return Result::Unconfirmed;
        if (!guardedInventoryCash(nowP.inventory, &v)) return faulted("character cash getter");
        if (v > before && v <= kMaxCash) {
            if (afterOut) *afterOut = v;
            int64_t cash = 0, bank = 0, stash = 0, total = 0;
            bool hud = false;
            if (guardedBalance(kCashRva, &cash) && guardedBalance(kBankRva, &bank) &&
                guardedBalance(kStashRva, &stash) && guardedBalance(kTotalRva, &total)) {
                hud = guardedHud(total, cash, stash, bank);
            }
            vlog("credit +%lld: %lld -> %lld (%d ms); game cash %lld; HUD %s",
                 static_cast<long long>(pay), static_cast<long long>(before), static_cast<long long>(v),
                 (i + 1) * 100, static_cast<long long>(cash), hud ? "posted" : "not posted");
            return Result::Ok;
        }
    }
    vlog("credit +%lld unconfirmed (stayed at %lld)", static_cast<long long>(pay), static_cast<long long>(before));
    return Result::Unconfirmed;
}

Result faulted(const char* where) {
    g_faulted = true;
    vlog("%s faulted; cash editing is off for this session", where);
    return Result::Faulted;
}

bool balance(int64_t* out) {
    if (!out || g_faulted || !check()) return false;
    return guardedBalance(kCashRva, out);
}

Result apply(bool absolute, int64_t v, int64_t* beforeOut, int64_t* afterOut) {
    if (g_faulted) return Result::Faulted;
    if (!check()) return Result::Unsupported;
    if (v < 1) return Result::Invalid;
    if (v > kWalletCap && absolute) v = kWalletCap;

    uint64_t ped = 0;
    if (!guardedPed(&ped)) return Result::NoPlayer;
    Scan scan{};
    scan.lookup = reinterpret_cast<ItemLookupFn>(g_base + kItemLookupRva);
    const int walked = guardedCollect(ped, &scan);
    if (walked == 3) return faulted("the inventory walk");
    if (walked != 0) return Result::NotReady;
    if (scan.count == 0) return Result::NoCashItem;

    int64_t q[8] = {};
    for (uint32_t k = 0; k < scan.count; ++k) {
        uint64_t def = 0;
        uint32_t type = 0;
        if (!peek(scan.items[k] + kDefOff, &def, 8) || !def || !peek(def + kDefHashOff, &type, 4) || type != kMoneyItem ||
            !peek(scan.items[k] + kQtyOff, &q[k], 8) || q[k] < 0 || q[k] > 1000000000000LL) {
            vlog("blocked: a cash item failed its checks (type %08X)", type);
            return Result::Invalid;
        }
    }
    int64_t qty = q[0], sum = 0;
    for (uint32_t k = 0; k < scan.count; ++k) sum += q[k];
    int64_t now = qty;
    if (!guardedBalance(kCashRva, &now)) return faulted("the balance getter");
    if (beforeOut) *beforeOut = now;
    if (sum != now) {
        vlog("blocked: wallet getter says %lld but cash stacks total %lld; no write performed",
             static_cast<long long>(now), static_cast<long long>(sum));
        return Result::Invalid;
    }

    if (!absolute && now >= kWalletCap) return Result::AtLimit;
    int64_t target = absolute ? v : now + v;
    if (target > kWalletCap) target = kWalletCap;
    int64_t nq[8] = {};
    for (uint32_t k = 0; k < scan.count; ++k) nq[k] = q[k];
    int64_t delta = target - now;
    nq[0] = qty + delta;
    if (nq[0] < 1) return Result::Invalid;
    for (uint32_t k = 0; k < scan.count; ++k) {
        if (nq[k] == q[k]) continue;
        if (!writable(scan.items[k] + kQtyOff, 8) || !guardedWrite64(scan.items[k] + kQtyOff, nq[k])) return faulted("the balance write");
    }

    int64_t after = nq[0], cash = -1, bank = 0, stash = 0, total = 0;
    bool hud = false;
    if (guardedBalance(kCashRva, &cash) && guardedBalance(kBankRva, &bank) && guardedBalance(kStashRva, &stash) &&
        guardedBalance(kTotalRva, &total)) {
        after = cash;
        hud = guardedHud(total, cash, stash, bank);
    }
    if (afterOut) *afterOut = after;
    vlog("%s %lld: stack %lld -> %lld; game cash %lld; HUD %s",
         absolute ? "set" : "add", static_cast<long long>(v), static_cast<long long>(qty),
         static_cast<long long>(nq[0]), static_cast<long long>(cash), hud ? "posted" : "not posted");
    if (after != target) {
        vlog("wallet update mismatch: game reports %lld, expected %lld",
             static_cast<long long>(after), static_cast<long long>(target));
        return Result::Invalid;
    }
    return Result::Ok;
}

}  // namespace wallet

// ============================================================================


struct HudNotice {
    const char* title = "FIGHT CLUB";
    uint32_t accent = 0xFF579EFFu;
    uint64_t until = 0;
    int lineCount = 0;
    char lines[7][48]{};
};
static HudNotice g_notices[3];
static int g_noticeCount = 0;

static bool notifyPlayer(const char* text) {
    if (!text || !text[0]) return false;
    if (g_noticeCount == 3) {
        g_notices[0] = g_notices[1];
        g_notices[1] = g_notices[2];
        --g_noticeCount;
    }
    HudNotice n{};
    std::string message(text);
    if (message.find("Survival") != std::string::npos || message.find("SURVIVAL") != std::string::npos) {
        n.title = "SURVIVAL";
        n.accent = 0xE65B83FFu;
    } else if (message.find("payout") != std::string::npos || message.find("wager") != std::string::npos) {
        n.title = "WAGER";
        n.accent = 0xF5B942FFu;
    } else if (message.find("Wave") != std::string::npos || message.find("wave") != std::string::npos ||
               message.find("Fighter") != std::string::npos) {
        n.title = "WAVE UPDATE";
        n.accent = 0x51E6D3FFu;
    }
    // Strip the repeated product prefix when the panel already supplies it.
    if (message.compare(0, 12, "Fight Club: ") == 0) message.erase(0, 12);
    else if (message.compare(0, 10, "Survival: ") == 0) message.erase(0, 10);
    size_t offset = 0;
    while (offset < message.size() && n.lineCount < 7) {
        size_t end = (std::min)(offset + size_t(36), message.size());
        if (end < message.size()) {
            const size_t space = message.rfind(' ', end);
            if (space != std::string::npos && space > offset) end = space;
        }
        const std::string line = message.substr(offset, end - offset);
        snprintf(n.lines[n.lineCount++], sizeof n.lines[0], "%s", line.c_str());
        offset = end;
        while (offset < message.size() && message[offset] == ' ') ++offset;
    }
    n.until = GetTickCount64() + 3500 + 650 * n.lineCount;
    g_notices[g_noticeCount++] = n;
    return true;
}

// ============================================================================
// Embedded Fight Club venues, map markers, bookers, and multi-fighter waves.
// ============================================================================
struct Venue {
    const char* name;
    float bx, by, bz;       // booker spot + map marker location
    float fx, fy, fz;       // fighter spawn center (challenge area)
    float radius;           // challenge venue radius (meters; 1 m ~= 3.28 ft)
    bool enabled;
};

static constexpr int kVenueCount = 2;
static const Venue kVenues[kVenueCount] = {
    { "Boxer Arena",        -2829.93f, -3337.71f, 4.99848f,  -2821.65f, -3345.59f, 5.38874f, 20.0f, true },
    { "Backyard Wrestling",  0.0f,      0.0f,     0.0f,       0.0f,      0.0f,     0.0f,     20.0f, false },
};

// Fixed organizer (booker) models per venue.
constexpr uint64_t kOrganizerModel[kVenueCount] = {
    0x17C9766743E7C80Full,   // sws_gymarg_m_00 — gym regular (Boxer Arena)
    0x00F91E15ECD4BD2Cull,   // fro_bikbr_m_01  — biker bro (Backyard Wrestling)
};
static const char* kOrganizerName[kVenueCount] = { "sws_gymarg_m_00", "fro_bikbr_m_01" };

// The career and survival hosts are placed from the player-provided in-game
// coordinate captures at the Boxer Arena. Their captured headings are radians.
struct FeatureHost {
    const char* id;
    const char* modelName;
    uint64_t model;
    float x, y, z, heading;
};
static const FeatureHost kCareerHost = {
    "career", "fro_bikbr_m_01", 0x00F91E15ECD4BD2Cull,
    -2832.87f, -3340.86f, 5.02f, 4.33605f
};
static const FeatureHost kSurvivalHost = {
    "survival", "ie_qqgym_f_00", 0x701ED448CB4ECAE7ull,
    -2827.28f, -3335.95f, 4.87f, 3.52953f
};

// Verified 1.0.2.1 melee WEAPONSPEC hashes (from NativeDB / weapons.tsv).
struct MeleeSpec { uint32_t hash; const char* name; };
static const MeleeSpec kMeleeWeapons[] = {
    { 0x29E48687u, "Baseball Bat" },
    { 0xA856495Au, "Aluminum Bat" },
    { 0x4969611Cu, "Combat Knife" },
    { 0x6B992EEEu, "Hunting Knife" },
    { 0x3DEF9F33u, "Switchblade" },
    { 0xA17B7528u, "Survival Knife" },
    { 0x8D6185FCu, "Bushcraft Knife" },
    { 0xBB98E9A9u, "EDC Knife" },
};

// Strictly human ped models (filtered against Kerosene human categories + ped_models.tsv).
struct OpponentModel { uint64_t key; const char* name; };
#include "challenger_pool.inc"
static constexpr uint64_t kPlayerModelKey = 0x6B13B6B43F959856ull;  // player_story000_00 (always streamed fallback)

// Name stems of law, police and security models: Kerosene's "Police & Law" list plus the stems its
// own cop detection uses. The pool file is already filtered with these (genpool.js); this is the
// guard for anything that gets past the file. Abbreviated kit names can hide a cop from this
// check, which is what isLawEnforcerPed() below is for.
static bool isPoliceChallenger(const char* modelName) {
    if (!modelName) return false;
    std::string n(modelName);
    for (char& c : n) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    static const char* const kLawStems[] = {
        "cop", "polic", "sheriff", "trooper", "swat", "marshal", "fbi", "lawman",
        "deputy", "ranger", "secur", "guard", "agent", "prison", "penitenti",
    };
    for (const char* stem : kLawStems)
        if (n.find(stem) != std::string::npos) return true;
    return false;
}

// Police status comes with the model (Kerosene research/bodyguards/POLICE.md, checked in game on
// 1.0.2.1): a police model is created in the game's COP relationship group, the law system runs
// it whatever a script sets, and no flag or group change takes that away. So a ped the game put in
// COP is a police ped no matter what its model is called.
static constexpr uint32_t kCopGroup = 0xA49E591Cu;  // joaat("COP")

static bool isLawEnforcerPed(const Ped& p) {
    static const bool supported = nativeExists(0xE84E1C71BD022F0Full) &&  // GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH
                                  nativeExists(0x9D26A0FB82422FB7ull);    // GET_PED_RELATIONSHIP_GROUP_HASH
    if (!supported) return false;
    return GET_PED_RELATIONSHIP_GROUP_HASH(p) == kCopGroup || GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(p) == kCopGroup;
}

// Verified 1.0.2.1 constants. (GTA world units are meters: 1 m ~= 3.28 ft.)
static constexpr DWORD    kFightKey = 'F';
static constexpr uint32_t kCashItem = 0x7C407083u;       // joaat("currency_cash")
static constexpr uint32_t kUnarmedSpec = 0x5595784Fu;    // verified Unarmed weapon hash in GTA VI 1.0.2.1
// This makes the marker participate in the map's Activity styling/filter. The
// pause-map Activities list is populated by UiMapDataProvider and is separate;
// blip styles and labels alone do not register a row or a new category there.
static constexpr uint32_t kVenueBlipStyle = 0xD369C67Cu;
static constexpr uint32_t kVenuePinkStyle = joaat("blip_style_objective");
static constexpr uint32_t kVenueBlipIcon  = joaat("blip_emoji_fist");       // GTA VI emoji fist sprite
static constexpr uint32_t kFightClubLabelKey = joaat("FIGHT_CLUB");

static constexpr int      kMaxWaveFighters = 6;
static constexpr int      kDownHealth = 20;              // Kerosene b1794606036: downed peds sit at 6-20 HP
static constexpr int      kKoMaxHealth = 35;             // the game's knockout flag only ends a fight at genuinely low HP
static constexpr int      kDownRagdollHealth = 100;      // Kerosene b1794606036: ragdoll only counts as KO at low HP

// On the canvas = knocked to the ground or getting up from it. The plugin never touches a fighter
// there (clearing its tasks stands it straight back up); how long it stays is what decides whether
// it was knocked out (kKeptDownMs, see updateFighter). Also tells a downed fighter from one that
// is fleeing or standing idle.
static constexpr uint64_t kLyingMemoryMs = 10'000;       // a low origin is "lying" this long after a ragdoll
static constexpr float    kLyingDrop = 0.5f;             // origin this far under its standing height: lying down

static constexpr uint64_t kWaveTimeoutMs = 240'000;
static constexpr uint64_t kKeptDownMs = 1'000;           // on the canvas this long at kDownRagdollHealth or under: out (the game's knockdowns run 1.1-2.4 s)
static constexpr uint64_t kDisarmTakedownMs = 5'000;     // the knockdown the disarm counter causes itself follows the weapon this closely
static constexpr uint64_t kRemoveDownedMs = 2'000;       // an out fighter is removed this long after it went down, up or not
static constexpr float    kFleeSpeed = 1.2f;             // out of combat, flagged fleeing and moving at least this fast: running for it
static constexpr uint64_t kFleeMoveMs = 1'000;           // ... for this long before anything is done about it
static constexpr float    kFleeFarDist = 10.0f;          // flagged fleeing and this far from you without being in combat: it isn't coming
static constexpr uint64_t kFleeFarMs = 3'000;
static constexpr uint64_t kFleeFarHurtFreeMs = 6'000;     // ... and unhurt this long: a fighter in the brawl is only waiting its turn
static constexpr int      kMaxResides = 2;               // times a runner is moved into the proven group before it's given up on
static constexpr int      kMaxReplacementsPerWave = 3;   // a wave where every fighter runs must still end
static constexpr uint64_t kRetaskAtMs = 3'000;           // a fighter out of combat gets its combat task back this often
static constexpr uint64_t kFleeStuckMs = 3'000;          // out of combat with the flee flag up this long, unhurt: its tasks are cleared, twice at most
static constexpr int      kFleeClears = 2;
static constexpr uint64_t kFleeClearHurtFreeMs = 1'500;  // a fighter hurt this recently is in a fight, not stuck
static constexpr uint64_t kCooldownMs = 4'000;
static constexpr uint64_t kDisarmShieldMs = 2'500;       // the disarm counter's finishing hit lands 0.8-1.5 s after the weapon leaves the hand
static constexpr float    kBookerInteractDist = 3.0f;    // ~10 ft
static constexpr float    kBookerPromptDist   = 3.0f;    // ~10 ft
static constexpr float    kBookerResetDist    = 5.0f;    // ~16 ft
static constexpr float    kHostInteractDist   = 2.2f;
static constexpr float    kBookerFaceDist     = 12.0f;  // inside this the booker turns to the player
static constexpr float    kTurnToleranceRad   = 0.14f;  // ~8 degrees: turn when further off than this

struct Fighter {
    Ped ped;
    char modelName[64] = {};
    int maxHp = 200;
    int prevHp = 200;            // health on this fighter's previous tick
    int postDisarmHp = 100;      // health it gets back up with after the one absorbed disarm knockout
    int ability = 1;
    bool melee = false;
    bool everHeldMelee = false;  // true once the rolled melee weapon is actually in hand
    bool disarmedOnce = false;   // melee fighter lost their weapon and now brawls with fists
    uint32_t meleeHash = 0;
    const char* meleeName = nullptr;
    uint64_t disarmShieldUntil = 0;  // a knockout before this instant is the disarm counter's finishing hit (0: none)
    uint64_t standingDisarmAt = 0;   // when it was disarmed on its feet (0: never)
    uint64_t canvasAt = 0;           // when the current stretch on the canvas began (0: on its feet)
    uint64_t outAt = 0;              // when it was scored out (0: still in the fight)
    uint64_t lastRetaskAt = 0;
    uint64_t lastRagdollAt = 0;
    uint64_t lastHurtAt = 0;         // when its health last dropped
    uint64_t fleeSince = 0;          // when it was last found out of combat with the flee flag up (0: not now)
    uint64_t fleeMoveSince = 0;      // when it was last found actually running (0: not now)
    uint64_t farSince = 0;           // when it was last found flagged and standing well away (0: not now)
    Hash ownGroup = 0;               // relationship group the model is created in
    Hash group = 0;                  // relationship group it fights under
    float standZ = 0.0f;         // origin height while on its feet (follows the floor it stands on)
    int armedFrames = 0;
    int fleeClears = 0;              // times its tasks were cleared for a stuck flee flag
    int retasks = 0;                 // combat tasks re-issued (only to keep the log short)
    int resides = 0;                 // times it was moved into the proven group for running without fighting
    bool engaged = false;            // has been in combat with the player
    bool down = false;
    bool vacated = false;            // slot left empty: its fighter ran off and nothing replaced it; never scored
    bool disarmTakedown = false;     // this stretch on the canvas is the disarm counter's own knockdown: it does not count
};

enum class State : int { Idle = 0, Fighting = 1, Cooldown = 2 };
static State    g_state = State::Idle;
static Fighter  g_fighters[kMaxWaveFighters];
static int      g_fighterCount = 0;

static uint64_t g_stateAt = 0;
static uint64_t g_waveAt = 0;
static uint32_t g_waveGameAt = 0;
static uint64_t g_lastBlipSyncAt = 0;
static uint64_t g_lastFistWarnAt = 0;
static uint64_t g_lastHintAt = 0;
static volatile long g_challenge = 0;
static int      g_playerArmedFrames = 0;

static int      g_venueTier[kVenueCount] = { 1, 1 };
static uint64_t g_careerWins = 0;
static uint64_t g_careerLosses = 0;
static uint64_t g_careerKnockouts = 0;
static int      g_careerBestTier = 1;
static int      g_careerBestSurvivalWave = 0;
static uint64_t g_careerExpandedUntil = 0;
static int      g_activeVenue = -1;
static bool     g_bookerPrompted = false;
static bool     g_careerPrompted = false;
static int      g_blipId[kVenueCount] = { 0, 0 };
static Ped      g_organizer[kVenueCount];
static Ped      g_careerHostPed;
static Ped      g_survivalHostPed;
static uint64_t g_lastHostEnsureAt = 0;
static uint64_t g_bookerTurnCompleteAt[kVenueCount] = {};
static uint64_t g_bookerLastTurnAt[kVenueCount] = {};

static int      g_ladderVenue = -1;
static int      g_ladderTier = 1;
static int      g_ladderWave = 0;        // waves cleared so far
static int      g_ladderTotalWaves = 2;  // total waves in this tier
static int      g_ladderTotalBeaten = 0; // total fighters defeated this ladder
static int64_t  g_ladderStake = 0;

// Relationship groups fighters fight under. A wave shares one group so its fighters don't brawl with each
// other. Some story characters are created in a group the game keeps friendly to the player: a fighter put
// there can't be targeted and runs instead of fighting (it first showed with cs_nate_bozer and cs_cal), and
// since a wave took its group from its first fighter, that spread to the whole wave and to every replacement.
// So the group a fighter has fought the player from is remembered and every later wave uses it, and a group
// fighters only ever ran from is remembered and never chosen again.
static Hash     g_goodWaveGroup = 0;
static Hash     g_fightGroup = 0;
static Hash     g_badWaveGroups[8] = {};
static int      g_badWaveGroupCount = 0;
static int      g_replacementsThisWave = 0;
static bool     g_survivalMode = false;
static int64_t  g_survivalEarned = 0;
static bool     g_survivalPrompted = false;
static bool     g_copsSuppressed = false;
static int      g_savedMaxWanted = 5;

// ---- tier scaling (waves + sliding 1-6 fighters per wave) ------------------
static int tierWaves(int tier) {
    if (tier <= 1) return 2;
    if (tier <= 3) return 3;
    if (tier <= 5) return 3 + (rand() % 2);  // 3-4 waves
    return 4;
}
static void tierFighterRange(int tier, int* lo, int* hi) {
    if (tier <= 1)      { *lo = 1; *hi = 2; }  // Tier 1:  1-2 fighters/wave
    else if (tier == 2) { *lo = 1; *hi = 3; }  // Tier 2:  1-3 fighters/wave
    else if (tier == 3) { *lo = 1; *hi = 4; }  // Tier 3:  1-4 fighters/wave
    else if (tier == 4) { *lo = 2; *hi = 5; }  // Tier 4:  2-5 fighters/wave
    else if (tier == 5) { *lo = 2; *hi = 6; }  // Tier 5:  2-6 fighters/wave
    else                { *lo = 3; *hi = 6; }  // Tier 6+: 3-6 fighters/wave
}
static int rollWaveFighterCount(int tier) {
    int lo = 1, hi = 2;
    tierFighterRange(tier, &lo, &hi);
    return lo + (rand() % (hi - lo + 1));
}
static int tierAbility(int tier) {
    if (tier <= 1) return rand() % 2;
    if (tier <= 3) return 1 + (rand() % 2);
    return 2;                                // Professional from tier 4
}
static int tierHealth(int tier) {
    const int hp = 120 + tier * 30 + (rand() % 45);
    return hp > 300 ? 300 : hp;
}
static int tierAccuracy(int tier) {
    const int acc = 8 + tier * 7 + (rand() % 8);
    return acc > 40 ? 40 : acc;
}
static int64_t tierWager(int tier) { return 250LL * tier; }
static int64_t tierPrize(int tier) { return 500LL * tier; }

// ---- geometry / helpers ----------------------------------------------------
static float dist2DSq(float x0, float y0, float x1, float y1) {
    const float dx = x0 - x1, dy = y0 - y1;
    return dx * dx + dy * dy;
}

// GTA VI headings are radians: 0 is north (+y), pi/2 west, the range is -pi..pi. (GTA V used
// degrees. The hosts' fixed headings are in the game's unit, and this is the same formula
// Kerosene checked in game.)
static constexpr float kPi = 3.14159265f;

static float headingToward(float x0, float y0, float x1, float y1) {
    return std::atan2(-(x1 - x0), y1 - y0);
}

static float headingDegrees(float heading) {
    const float deg = heading * (180.0f / kPi);
    return deg < 0.0f ? deg + 360.0f : deg;
}

// Smallest angle between two headings, in radians.
static float headingDifference(float a, float b) {
    float d = std::fmod(std::fabs(a - b), 2.0f * kPi);
    return d > kPi ? 2.0f * kPi - d : d;
}

static constexpr uint64_t kRandomCopsHoldMs = 750;  // SET_CREATE_RANDOM_COPS is a switch, not a per-frame native:
static uint64_t g_lastRandomCopsHoldAt = 0;        // held now and then in case a script turns it back

static void setCopsSuppressed(const Ped& me, bool suppress) {
    static const bool randomCopsToggle = nativeExists(0xFDB2AC92EFD1974Dull);  // PED::SET_CREATE_RANDOM_COPS
    if (suppress) {
        if (!g_copsSuppressed) {
            const int cur = GET_MAX_WANTED_LEVEL();
            g_savedMaxWanted = (cur > 0 && cur <= 5) ? cur : 5;
            g_copsSuppressed = true;
            g_lastRandomCopsHoldAt = 0;
            logLine("FightClub: wanted level suppressed for bout (no cops, no random police)");
        }
        SET_MAX_WANTED_LEVEL(0);
        CLEAR_PLAYER_WANTED_LEVEL(me);
        _SET_DISABLE_PLAYER_WANTED_LEVEL(me, TRUE);
        SET_POLICE_IGNORE_PLAYER(me, TRUE);
        // The wanted level off stops the police that come for you; this also stops the ambient
        // patrols from being created around the ring (the way Kerosene's No Random Police holds it).
        const uint64_t now = GetTickCount64();
        if (randomCopsToggle && now - g_lastRandomCopsHoldAt >= kRandomCopsHoldMs) {
            g_lastRandomCopsHoldAt = now;
            SET_CREATE_RANDOM_COPS(FALSE);
        }
    } else if (g_copsSuppressed) {
        g_copsSuppressed = false;
        _SET_DISABLE_PLAYER_WANTED_LEVEL(me, FALSE);
        SET_POLICE_IGNORE_PLAYER(me, FALSE);
        SET_MAX_WANTED_LEVEL(g_savedMaxWanted > 0 ? g_savedMaxWanted : 5);
        if (randomCopsToggle) SET_CREATE_RANDOM_COPS(TRUE);
        logLine("FightClub: wanted level restored");
    }
}

static void toState(State s) {
    g_state = s;
    g_stateAt = GetTickCount64();
    if (s == State::Fighting) {
        g_waveAt = g_stateAt;
        g_playerArmedFrames = 0;
    } else {
        g_playerArmedFrames = 0;
        g_bookerPrompted = false;
        if (s == State::Cooldown && g_fightGroup != 0) {
            PED::REMOVE_RELATIONSHIP_GROUP(g_fightGroup);
            g_fightGroup = 0;
            g_goodWaveGroup = 0;
            g_badWaveGroupCount = 0;
            for (Hash& group : g_badWaveGroups) group = 0;
            logLine("FightClub: removed the private challenger relationship group");
        }
    }
}

static bool fistsOnly() {
    static const bool v = [] {
        const char* s = std::getenv("LARP_FIST_ONLY");
        return !s || std::strcmp(s, "0") != 0;
    }();
    return v;
}

// Authoritative pocket cash: prefers the active ped's own inventory getter,
// then the global story wallet getter, then the inventory native.
static int64_t playerPocketCash(const Ped& me) {
    int64_t cash = 0;
    if (wallet::cashOf(me, &cash) == wallet::Result::Ok) return cash;
    if (wallet::balance(&cash)) return cash;
    const int inv = _INVENTORY_GET_INVENTORY_ID_FROM_PED(me);
    if (inv == 0 || inv == -1) return -1;
    return _INVENTORY_GET_INVENTORY_ITEM_COUNT_WITH_ITEMID(inv, kCashItem, TRUE);
}

// ---- persistence (tiers + reload cleanup beside the .asi) ------------------
static std::string pluginPath(const char* file) {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(g_self, path, MAX_PATH);
    std::string dir(path);
    const size_t slash = dir.find_last_of("\\/");
    if (slash != std::string::npos) dir.resize(slash + 1);
    return dir + file;
}

static void loadTiers() {
    std::ifstream in(pluginPath("fightclub-state.ini"));
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        unsigned slot = 0;
        int tier = 1;
        if (sscanf(line.c_str(), "tier=%u=%d", &slot, &tier) == 2 && slot < static_cast<unsigned>(kVenueCount))
            g_venueTier[slot] = tier < 1 ? 1 : tier;
        unsigned long long value = 0;
        if (sscanf(line.c_str(), "career_wins=%llu", &value) == 1) g_careerWins = value;
        else if (sscanf(line.c_str(), "career_losses=%llu", &value) == 1) g_careerLosses = value;
        else if (sscanf(line.c_str(), "career_kos=%llu", &value) == 1) g_careerKnockouts = value;
        else if (sscanf(line.c_str(), "career_best_tier=%d", &tier) == 1) g_careerBestTier = tier < 1 ? 1 : tier;
        else if (sscanf(line.c_str(), "career_best_survival_wave=%d", &tier) == 1)
            g_careerBestSurvivalWave = tier < 0 ? 0 : tier;
    }
}

static void saveTiers() {
    std::ofstream out(pluginPath("fightclub-state.ini"), std::ios::trunc);
    for (int i = 0; i < kVenueCount; i++)
        out << "tier=" << i << "=" << g_venueTier[i] << "\n";
    out << "career_wins=" << g_careerWins << "\n";
    out << "career_losses=" << g_careerLosses << "\n";
    out << "career_kos=" << g_careerKnockouts << "\n";
    out << "career_best_tier=" << g_careerBestTier << "\n";
    out << "career_best_survival_wave=" << g_careerBestSurvivalWave << "\n";
}

static void recordCareerWin() {
    ++g_careerWins;
    g_careerKnockouts += static_cast<uint64_t>(g_ladderTotalBeaten > 0 ? g_ladderTotalBeaten : 0);
    if (g_ladderTier + 1 > g_careerBestTier) g_careerBestTier = g_ladderTier + 1;
    saveTiers();
}

static void recordCareerLoss() {
    ++g_careerLosses;
    g_careerKnockouts += static_cast<uint64_t>(g_ladderTotalBeaten > 0 ? g_ladderTotalBeaten : 0);
    saveTiers();
}

static void showCareerRecord() {
    g_careerExpandedUntil = GetTickCount64() + 8000;
    char line[192];
    snprintf(line, sizeof line,
             "Career Record — W %llu | L %llu | KOs %llu | Best Tier %d | Best Survival Wave %d",
             static_cast<unsigned long long>(g_careerWins),
             static_cast<unsigned long long>(g_careerLosses),
             static_cast<unsigned long long>(g_careerKnockouts),
             g_careerBestTier, g_careerBestSurvivalWave);
    logLine(line);
}

static void deleteEntity(Entity& e) {
    if (!e.valid()) return;
    if (DOES_ENTITY_EXIST(e)) {
        SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
        Entity ref = e;
        if (IS_ENTITY_A_PED(ref))
            DELETE_PED(reinterpret_cast<Any>(&ref));
        else
            DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    e = Entity{};
}

// ---- map markers (blips at the embedded booker coords) ---------------------
static bool blipsAvailable() {
    static int checked = 0;
    static bool ok = false;
    if (!checked) {
        checked = 1;
        ok = nativeExists(0x09692FFDAAB262ACull) &&  // MAP::BLIP_ADD_FOR_COORDS
             nativeExists(0xF812ADA38B08B2CDull) &&  // HUD::SET_BLIP_SPRITE
             nativeExists(0x665C250F429D2678ull) &&  // MAP::_BLIP_ADD_STYLE
             nativeExists(0x84D05DA82C78BBE9ull) &&  // HUD::SET_BLIP_SCALE
             nativeExists(0xBF7F4C4E327D05E8ull) &&  // HUD::DOES_BLIP_EXIST
             nativeExists(0xB8555AB50D3C3625ull);    // HUD::REMOVE_BLIP
        if (!ok) logLine("FightClub map markers: required blip natives missing on this build");
    }
    return ok;
}

static void removeBlip(int& blip) {
    if (!blip) return;
    if (blipsAvailable() && DOES_BLIP_EXIST(blip)) {
        alignas(16) uint64_t cell[2] = { static_cast<uint64_t>(static_cast<uint32_t>(blip)), 0 };
        REMOVE_BLIP(static_cast<Any>(reinterpret_cast<uintptr_t>(cell)));
    }
    blip = 0;
}

static void saveSessionHandles() {
    std::ofstream out(pluginPath("fightclub-session.tmp"), std::ios::trunc);
    if (!out) return;
    out << static_cast<unsigned long>(GetCurrentProcessId()) << "\n";
    for (int i = 0; i < kVenueCount; i++) {
        char line[96];
        snprintf(line, sizeof line, "slot=%d blip=%d org=%llX:%llX\n",
                 i, g_blipId[i],
                 static_cast<unsigned long long>(g_organizer[i].a),
                 static_cast<unsigned long long>(g_organizer[i].b));
        out << line;
    }
    out << "npc=career=" << std::hex
        << static_cast<unsigned long long>(g_careerHostPed.a) << ":"
        << static_cast<unsigned long long>(g_careerHostPed.b) << "\n";
    out << "npc=survival=" << std::hex
        << static_cast<unsigned long long>(g_survivalHostPed.a) << ":"
        << static_cast<unsigned long long>(g_survivalHostPed.b) << "\n";
}

static void cleanupSessionLeftovers() {
    std::ifstream in(pluginPath("fightclub-session.tmp"));
    if (!in) return;
    std::string first;
    if (!std::getline(in, first)) return;
    const unsigned long pid = std::strtoul(first.c_str(), nullptr, 10);
    if (pid != static_cast<unsigned long>(GetCurrentProcessId())) return;
    int removedBlips = 0, removedOrgs = 0, removedHosts = 0;
    std::string line;
    while (std::getline(in, line)) {
        int slot = -1, blip = 0;
        unsigned long long oa = 0, ob = 0;
        if (sscanf(line.c_str(), "slot=%d blip=%d org=%llX:%llX", &slot, &blip, &oa, &ob) == 4) {
            if (blip != 0 && blipsAvailable() && DOES_BLIP_EXIST(blip)) {
                removeBlip(blip);
                ++removedBlips;
            }
            Ped oldOrg;
            oldOrg.a = oa;
            oldOrg.b = ob;
            if (oldOrg.valid() && DOES_ENTITY_EXIST(oldOrg) && IS_ENTITY_A_PED(oldOrg)) {
                deleteEntity(oldOrg);
                ++removedOrgs;
            }
            continue;
        }
        char npcId[24] = {};
        if (sscanf(line.c_str(), "npc=%23[^=]=%llX:%llX", npcId, &oa, &ob) == 3) {
            Ped oldNpc;
            oldNpc.a = oa;
            oldNpc.b = ob;
            if (oldNpc.valid() && DOES_ENTITY_EXIST(oldNpc) && IS_ENTITY_A_PED(oldNpc)) {
                deleteEntity(oldNpc);
                ++removedHosts;
            }
        }
    }
    if (removedBlips || removedOrgs || removedHosts) {
        char msg[128];
        snprintf(msg, sizeof msg, "FightClub: cleaned up %d leftover blip(s), %d booker(s), and %d feature host(s)",
                 removedBlips, removedOrgs, removedHosts);
        logLine(msg);
    }
    saveSessionHandles();
}

static void ensureVenueBlips() {
    if (!blipsAvailable()) return;
    bool changed = false;
    for (int i = 0; i < kVenueCount; i++) {
        if (!kVenues[i].enabled) continue;
        if (g_blipId[i] != 0 && DOES_BLIP_EXIST(g_blipId[i])) continue;
        Vector3 at;
        at.x = kVenues[i].bx;
        at.y = kVenues[i].by;
        at.z = kVenues[i].bz;
        const int b = BLIP_ADD_FOR_COORDS(kVenueBlipStyle, at);
        if (b != 0 && b != -1) {
            const bool pinkStyleAdded = _BLIP_ADD_STYLE(b, kVenuePinkStyle) != FALSE;
            SET_BLIP_SPRITE(b, kVenueBlipIcon, FALSE);
            SET_BLIP_SCALE(b, 1.2f);
            // Set the blip label key and raw display label for map/UI text.
            // This alone does not register a row in the Activities provider.
            _0xDDBB343E2839E45E(b, static_cast<int>(kFightClubLabelKey));
            WAIT(0);
            g_blipId[i] = b;
            changed = true;
            char line[224];
            snprintf(line, sizeof line, "FightClub map marker: %s blip %d (coordinate-native; Activity-base style; objective-style overlay; fist sprite; label key %08X) at (%.1f, %.1f, %.1f) [style overlay %s]",
                     kVenues[i].name, b, kFightClubLabelKey, at.x, at.y, at.z,
                     pinkStyleAdded ? "accepted" : "rejected");
            logLine(line);
        }
    }
    if (changed) saveSessionHandles();
}

// ---- venue / booker proximity ----------------------------------------------
static int venueAt(const Ped& me) {
    const Vector3 here = GET_ENTITY_COORDS(me, FALSE);
    for (int i = 0; i < kVenueCount; i++) {
        if (!kVenues[i].enabled) continue;
        const float r2 = kVenues[i].radius * kVenues[i].radius;
        if (dist2DSq(here.x, here.y, kVenues[i].bx, kVenues[i].by) < r2 ||
            dist2DSq(here.x, here.y, kVenues[i].fx, kVenues[i].fy) < r2) {
            return i;
        }
    }
    return -1;
}

static float distanceToBooker(const Ped& me, int slot) {
    const Vector3 here = GET_ENTITY_COORDS(me, FALSE);
    float bx = kVenues[slot].bx, by = kVenues[slot].by;
    if (g_organizer[slot].valid() && DOES_ENTITY_EXIST(g_organizer[slot])) {
        const Vector3 bp = GET_ENTITY_COORDS(g_organizer[slot], FALSE);
        bx = bp.x;
        by = bp.y;
    }
    return std::sqrt(dist2DSq(here.x, here.y, bx, by));
}

static float distanceToFeatureHost(const Ped& me, const Ped& hostPed, const FeatureHost& host) {
    const Vector3 here = GET_ENTITY_COORDS(me, FALSE);
    float x = host.x, y = host.y;
    if (hostPed.valid() && DOES_ENTITY_EXIST(hostPed)) {
        const Vector3 p = GET_ENTITY_COORDS(hostPed, FALSE);
        x = p.x;
        y = p.y;
    }
    return std::sqrt(dist2DSq(here.x, here.y, x, y));
}

static bool isTargetingBooker(int slot) {
    if (!g_organizer[slot].valid() || !DOES_ENTITY_EXIST(g_organizer[slot])) return false;
    for (int idx : { -1, 0 }) {
        Ped t;
        if (GET_PLAYER_TARGET_ENTITY(idx, reinterpret_cast<Any>(&t)) && t == g_organizer[slot]) return true;
        if (GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(idx, reinterpret_cast<Any>(&t)) && t == g_organizer[slot]) return true;
        for (int flags = 0; flags < 4; flags++) {
            Ped it;
            if (GET_PLAYER_INTERACTION_TARGET_ENTITY(idx, reinterpret_cast<Any>(&it),
                                                     flags & 1, (flags & 2) != 0) &&
                it == g_organizer[slot]) {
                return true;
            }
        }
    }
    return false;
}

// ---- model streaming + spawning --------------------------------------------
static void streamRequestModel(uint64_t key) {
    nativeInit(0x9DB903CF05D701C5ull);   // REQUEST_MODEL (64-bit model key, p1)
    nativePush64(key);
    nativePush64(TRUE);
    nativeCall();
}

static bool streamModelLoaded(uint64_t key) {
    nativeInit(0x622A2E49ED7C4747ull);   // HAS_MODEL_LOADED (64-bit model key)
    nativePush64(key);
    return nativeCall()[0] != 0;
}

// ---- ground seating for the frozen venue NPCs --------------------------------
// A frozen ped never falls, so a booker or host has to be standing on the real floor BEFORE it
// is frozen (frozen straight after the spawn it stays wherever the spawn height left it). After
// spawnPed the game is asked to place the ped on the ground; from then on the ped is sampled once
// per tick and frozen only once it has held still for a moment without the game calling it in
// the air. One that is still falling just keeps falling, unfrozen, until it has landed.
struct SeatState {
    uint64_t startedAt = 0;    // when seating began (0: none in progress)
    uint64_t stillSince = 0;   // last sample the ped moved on
    float lastZ = 0.0f;
    int placements = 0;        // times the game's own placement accepted the ped
    bool done = false;         // frozen
};
static constexpr uint64_t kSeatStillMs = 400, kSeatMaxWaitMs = 2500;
static constexpr float kSeatMoveEps = 0.01f, kSeatFloorTolerance = 1.5f;
static SeatState g_organizerSeat[kVenueCount];
static SeatState g_careerHostSeat;
static SeatState g_survivalHostSeat;

// Ground height under x/y from the game's own probe (the call Kerosene uses on 1.0.2.1). It only
// answers where collision has streamed in, and it answers the highest surface: a roof over an
// indoor venue comes back as that roof, so callers compare it with the height they expect.
static bool groundZAt(float x, float y, float* z) {
    static const bool supported = nativeExists(0x9CE61954D5D63565ull);  // GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD
    if (!supported) return false;
    alignas(16) float found[4] = {};
    alignas(16) float normal[4] = {};
    Vector3 at;
    at.x = x;
    at.y = y;
    at.z = 1000.0f;
    if (GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(at, reinterpret_cast<Any>(found), reinterpret_cast<Any>(normal)) == FALSE)
        return false;
    *z = found[0];
    return std::isfinite(*z);
}

// Right after spawnPed: give the new ped's physics a frame to attach, then ask the game to seat
// it. The caller keeps the NPC unfrozen until tickSeat() reports it done.
static void beginSeat(SeatState& s, const Ped& ped) {
    s = SeatState{};
    WAIT(0);
    s.placements = PLACE_ENTITY_ON_GROUND_PROPERLY(ped, FALSE) != FALSE ? 1 : 0;
    WAIT(0);
    s.lastZ = GET_ENTITY_COORDS(ped, FALSE).z;
    s.startedAt = GetTickCount64();
    s.stillSince = s.startedAt;
}

// One seating sample per tick. Returns true once the ped is seated and frozen.
static bool tickSeat(SeatState& s, const Ped& ped, const char* id, float spawnZ) {
    if (s.done) return true;
    if (!ped.valid() || !DOES_ENTITY_EXIST(ped)) return false;
    const uint64_t now = GetTickCount64();
    const Vector3 at = GET_ENTITY_COORDS(ped, FALSE);
    if (std::fabs(at.z - s.lastZ) > kSeatMoveEps) s.stillSince = now;
    s.lastZ = at.z;
    const bool waitedOut = now - s.startedAt >= kSeatMaxWaitMs;
    if (now - s.stillSince < kSeatStillMs && !waitedOut) return false;  // still moving: never freeze a falling ped
    if (!waitedOut && IS_ENTITY_IN_AIR(ped) != FALSE) return false;     // holding still with nothing under it yet
    if (waitedOut) {
        // Not confirmed in time: one more go with the game's own placement, then hold it where it is.
        s.placements += PLACE_ENTITY_ON_GROUND_PROPERLY(ped, FALSE) != FALSE ? 1 : 0;
    }
    FREEZE_ENTITY_POSITION(ped, TRUE);
    s.done = true;

    float floor = 0.0f;
    char floorText[24] = "none";
    if (groundZAt(at.x, at.y, &floor) && std::fabs(floor - spawnZ) <= kSeatFloorTolerance)
        snprintf(floorText, sizeof floorText, "%.2f", floor);
    char line[224];
    snprintf(line, sizeof line,
             "host %s: %s on the floor, frozen (spawn z %.2f, frozen z %.2f, floor %s, %llu ms, game placement %d)",
             id, waitedOut ? "seated, unconfirmed" : "seated", spawnZ, at.z, floorText,
             static_cast<unsigned long long>(now - s.startedAt), s.placements);
    logLine(line);
    return true;
}

// Every venue NPC that is not frozen yet gets its seating sample.
static void seatVenueNpcs() {
    for (int i = 0; i < kVenueCount; i++)
        if (g_organizerSeat[i].startedAt != 0 && !g_organizerSeat[i].done)
            tickSeat(g_organizerSeat[i], g_organizer[i], "booker", kVenues[i].bz);
    if (g_careerHostSeat.startedAt != 0 && !g_careerHostSeat.done)
        tickSeat(g_careerHostSeat, g_careerHostPed, kCareerHost.id, kCareerHost.z);
    if (g_survivalHostSeat.startedAt != 0 && !g_survivalHostSeat.done)
        tickSeat(g_survivalHostSeat, g_survivalHostPed, kSurvivalHost.id, kSurvivalHost.z);
}

static bool ensureOrganizer(int slot, const Venue& v) {
    if (g_organizer[slot].valid() && DOES_ENTITY_EXIST(g_organizer[slot]) && !IS_ENTITY_DEAD(g_organizer[slot]))
        return true;

    const uint64_t key = kOrganizerModel[slot];
    streamRequestModel(key);
    int waited = 0;
    while (!streamModelLoaded(key) && waited < 4000) {
        WAIT(50);
        waited += 50;
    }
    if (!streamModelLoaded(key)) {
        char line[128];
        snprintf(line, sizeof line, "booker: %s never streamed (%d ms)", kOrganizerName[slot], waited);
        logLine(line);
        return false;
    }

    Vector3 at;
    at.x = v.bx;
    at.y = v.by;
    at.z = v.bz;
    const float facingRing = headingToward(v.bx, v.by, v.fx, v.fy);
    Ped t;
    if (!spawnPed(key, at, facingRing, &t)) {
        logLine("booker: spawnPed refused (see ViceHook.log)");
        return false;
    }

    // Nothing here locks the position: tickSeat() freezes the booker once it stands on the floor.
    SET_ENTITY_VISIBLE(t, TRUE);
    beginSeat(g_organizerSeat[slot], t);
    SET_ENTITY_INVINCIBLE(t, TRUE);
    SET_ENTITY_CAN_BE_DAMAGED(t, FALSE);
    SET_PED_CONFIG_FLAG(t, 9, TRUE); // NeverEverTargetThisPed: exclude from player target selection.
    SET_PED_CAN_RAGDOLL(t, FALSE);
    SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(t, FALSE);
    SET_ENTITY_AS_MISSION_ENTITY(t, TRUE, TRUE);
    _SET_PED_LAW_BEHAVIOUR(t, 0);
    SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(t, TRUE);
    SET_PED_FLEE_ATTRIBUTES(t, 0x7FF, FALSE);
    SET_PED_KEEP_TASK(t, TRUE);
    TASK_STAND_STILL(t, 3'600'000);
    g_organizer[slot] = t;
    saveSessionHandles();

    char line[176];
    snprintf(line, sizeof line, "booker: %s placed at %s (%.1f, %.1f, %.1f, heading %.0f); freezing once seated on the floor",
             kOrganizerName[slot], v.name, v.bx, v.by, v.bz, headingDegrees(facingRing));
    logLine(line);
    return true;
}

static void protectFeatureHost(const Ped& ped) {
    // No position freeze here: tickSeat() freezes a host once it stands on the floor.
    SET_ENTITY_VISIBLE(ped, TRUE);
    SET_ENTITY_INVINCIBLE(ped, TRUE);
    SET_ENTITY_CAN_BE_DAMAGED(ped, FALSE);
    SET_PED_CONFIG_FLAG(ped, 9, TRUE); // NeverEverTargetThisPed.
    SET_PED_CAN_BE_TARGETED_WHEN_INJURED(ped, FALSE);
    SET_PED_CAN_RAGDOLL(ped, FALSE);
    SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(ped, FALSE);
    SET_ENTITY_AS_MISSION_ENTITY(ped, TRUE, TRUE);
    _SET_PED_LAW_BEHAVIOUR(ped, 0);
    SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, TRUE);
    SET_PED_FLEE_ATTRIBUTES(ped, 0x7FF, FALSE);
    SET_PED_KEEP_TASK(ped, TRUE);
    TASK_STAND_STILL(ped, 3'600'000);
}

static bool ensureFeatureHost(const FeatureHost& host, Ped& handle, SeatState& seat) {
    if (handle.valid() && DOES_ENTITY_EXIST(handle) && !IS_ENTITY_DEAD(handle)) return true;

    streamRequestModel(host.model);
    int waited = 0;
    while (!streamModelLoaded(host.model) && waited < 4000) {
        WAIT(50);
        waited += 50;
    }
    if (!streamModelLoaded(host.model)) {
        char line[128];
        snprintf(line, sizeof line, "host %s: model %s did not stream (%d ms)",
                 host.id, host.modelName, waited);
        logLine(line);
        return false;
    }

    Vector3 at;
    at.x = host.x;
    at.y = host.y;
    at.z = host.z;
    Ped ped;
    if (!spawnPed(host.model, at, host.heading, &ped)) {
        char line[128];
        snprintf(line, sizeof line, "host %s: spawn failed for %s", host.id, host.modelName);
        logLine(line);
        return false;
    }

    SET_ENTITY_VISIBLE(ped, TRUE);
    beginSeat(seat, ped);
    protectFeatureHost(ped);
    handle = ped;
    saveSessionHandles();

    char line[192];
    snprintf(line, sizeof line, "host %s: %s placed at (%.2f, %.2f, %.2f, heading %.5f), invincible, non-targetable; freezing once seated on the floor",
             host.id, host.modelName, host.x, host.y, host.z, host.heading);
    logLine(line);
    return true;
}

static void ensureFeatureHosts() {
    ensureFeatureHost(kCareerHost, g_careerHostPed, g_careerHostSeat);
    ensureFeatureHost(kSurvivalHost, g_survivalHostPed, g_survivalHostSeat);
}

// Spawns one human challenger at the venue fighter spawn area, offset by slot
// so multi-fighter waves stand side-by-side instead of overlapping.
static bool spawnOneChallenger(const Venue& v, const Ped& me, int slotIdx, int slotCount,
                               Ped* out, char* modelName, size_t nameCap) {
    // Spread fighters along a neat arc around v.fx/v.fy (~1.8 m apart).
    float offX = 0.0f, offY = 0.0f;
    if (slotCount > 1) {
        const float angle = (2.0f * kPi * static_cast<float>(slotIdx)) / static_cast<float>(slotCount)
                            + static_cast<float>(rand() % 30) * (kPi / 180.0f);
        const float radius = slotCount >= 5 ? 2.2f : 1.7f;
        offX = std::cos(angle) * radius;
        offY = std::sin(angle) * radius;
    } else {
        offX = static_cast<float>(rand() % 21 - 10) / 10.0f;
        offY = static_cast<float>(rand() % 21 - 10) / 10.0f;
    }

    Vector3 spot;
    spot.x = v.fx + offX;
    spot.y = v.fy + offY;
    spot.z = v.fz;

    const Vector3 mePos = GET_ENTITY_COORDS(me, FALSE);
    const float facingMe = headingToward(spot.x, spot.y, mePos.x, mePos.y);

    const int poolSize = static_cast<int>(sizeof(kChallengerModels) / sizeof(kChallengerModels[0]));
    constexpr int kMaxPoolTries = 8;
    const int stride = 1 + (rand() % (poolSize > 1 ? poolSize - 1 : 1));
    const int first = rand() % poolSize;

    for (int attempt = 0; attempt <= kMaxPoolTries; ++attempt) {
        const bool fallback = (attempt == kMaxPoolTries);
        const OpponentModel m = fallback
            ? OpponentModel{ kPlayerModelKey, "player_story000_00 (fallback)" }
            : kChallengerModels[(first + attempt * stride) % poolSize];

        if (isPoliceChallenger(m.name)) {
            char line[128];
            snprintf(line, sizeof line, "ladder spawn: excluded police model %s", m.name);
            logLine(line);
            continue;
        }

        streamRequestModel(m.key);
        int waited = 0;
        while (!streamModelLoaded(m.key) && waited < 2500) {
            WAIT(50);
            waited += 50;
        }
        if (!streamModelLoaded(m.key)) {
            char line[160];
            snprintf(line, sizeof line, "ladder spawn: %s timed out (%d ms), trying next model", m.name, waited);
            logLine(line);
            continue;
        }

        Ped t;
        if (!spawnPed(m.key, spot, facingMe, &t)) {
            char line[160];
            snprintf(line, sizeof line, "ladder spawn: spawnPed refused %s, trying next model", m.name);
            logLine(line);
            continue;
        }

        // Runtime human guard: never allow any non-human ped into the ring.
        if (!IS_PED_HUMAN(t)) {
            char line[160];
            snprintf(line, sizeof line, "ladder spawn: rejected non-human model %s", m.name);
            logLine(line);
            deleteEntity(t);
            continue;
        }

        // Runtime law guard: an abbreviated kit name can hide a police model; the group the game
        // creates it in can't. Log the name so it can be dropped from the pool file too.
        if (isLawEnforcerPed(t)) {
            char line[192];
            snprintf(line, sizeof line, "ladder spawn: rejected police model %s (the game creates it in the COP group)", m.name);
            logLine(line);
            deleteEntity(t);
            continue;
        }

        SET_ENTITY_VISIBLE(t, TRUE);
        SET_ENTITY_AS_MISSION_ENTITY(t, TRUE, TRUE);
        SET_ENTITY_HEALTH(t, GET_PED_MAX_HEALTH(t), Ped{}, FALSE, FALSE);
        *out = t;
        if (modelName) snprintf(modelName, nameCap, "%s", m.name);

        char line[192];
        snprintf(line, sizeof line, "ladder spawn [%d/%d]: %s at (%.1f, %.1f, %.1f) facing %.0f",
                 slotIdx + 1, slotCount, m.name, spot.x, spot.y, spot.z, headingDegrees(facingMe));
        logLine(line);
        return true;
    }
    return false;
}

// ---- weapon / fists restriction --------------------------------------------
static uint32_t currentWeapon(const Ped& p) {
    alignas(16) uint64_t out[2] = {};
    GET_CURRENT_PED_WEAPON(p, reinterpret_cast<Any>(out), 0, FALSE);
    return static_cast<uint32_t>(out[0]);
}

static bool isHoldingWeapon(const Ped& p) {
    const uint32_t w = currentWeapon(p);
    if (w != 0) return w != kUnarmedSpec;
    return IS_PED_ARMED(p, 1) != FALSE;
}

static void dropAndDeleteWeapon(const Ped& p) {
    Entity dropped = MAKE_PED_DROP_WEAPON(p, TRUE, 0, FALSE, FALSE);
    if (dropped.valid()) deleteEntity(dropped);
}

static void enforcePlayerFists(const Ped& me, bool fighting) {
    if (!isHoldingWeapon(me)) {
        g_playerArmedFrames = 0;
        return;
    }
    // Use GTA VI's real unarmed hash (0x5595784F) to holster immediately without
    // destroying story inventory weapons.
    SET_CURRENT_PED_WEAPON(me, kUnarmedSpec, TRUE, 0, FALSE, FALSE, 0);

    if (fighting) {
        ++g_playerArmedFrames;
        const uint64_t now = GetTickCount64();
        if (now - g_lastFistWarnAt >= 5000) {
            g_lastFistWarnAt = now;
            notifyPlayer("Fight Club: fists only — weapons are restricted!");
            logLine("fists: player tried to draw a weapon during a bout (holstered to fists)");
        }
        if (g_playerArmedFrames >= 12) {
            dropAndDeleteWeapon(me);
            SET_CURRENT_PED_WEAPON(me, kUnarmedSpec, TRUE, 0, FALSE, FALSE, 0);
            g_playerArmedFrames = 0;
            logLine("fists: weapon refused to holster — dropped and deleted");
        }
    }
}

static void enforcePlayerMeleeOnly(const Ped& me, bool fighting) {
    const uint32_t w = currentWeapon(me);
    if (w == 0 || w == kUnarmedSpec || IS_WEAPON_MELEE_WEAPON(w) != FALSE) {
        g_playerArmedFrames = 0;
        return;
    }

    SET_CURRENT_PED_WEAPON(me, kUnarmedSpec, TRUE, 0, FALSE, FALSE, 0);
    if (!fighting) return;

    const uint64_t now = GetTickCount64();
    if (now - g_lastFistWarnAt >= 5000) {
        g_lastFistWarnAt = now;
        notifyPlayer("Survival: fists and melee weapons only — firearms are restricted.");
        logLine("survival: player tried to draw a non-melee weapon; holstered to fists");
    }
    g_playerArmedFrames = 0; // Keep owned firearms in inventory; only block their use during survival.
}

// Challengers are restricted to FISTS AND MELEE WEAPONS ONLY — never force
// fists on a melee-armed fighter; only strip firearms / non-melee weapons.
static void enforceFighterWeapons(Fighter& f) {
    const uint32_t w = currentWeapon(f.ped);
    if (w == 0 || w == kUnarmedSpec) {
        f.armedFrames = 0;
        return;
    }
    if (w == f.meleeHash || IS_WEAPON_MELEE_WEAPON(w) != FALSE) {
        f.armedFrames = 0;
        return;
    }
    // Non-melee weapon (firearm / throwable): switch back to melee or fists and drop the gun.
    const uint32_t fallback = (f.melee && f.meleeHash != 0) ? f.meleeHash : kUnarmedSpec;
    SET_CURRENT_PED_WEAPON(f.ped, fallback, TRUE, 0, FALSE, FALSE, 0);
    dropAndDeleteWeapon(f.ped);
    SET_CURRENT_PED_WEAPON(f.ped, fallback, TRUE, 0, FALSE, FALSE, 0);
    ++f.armedFrames;
}

// ---- GTA VI 1.0.2.1 combat attributes & floats (b1794606036) ---------------
static void applyCombatFlags(const Ped& t) {
    SET_PED_FLEE_ATTRIBUTES(t, 0x7FF, FALSE);

    // Verified Xbox Series 1.0.2.1 (build 1794606036) BehaviourFlags table:
    SET_PED_COMBAT_ATTRIBUTES(t, 7,   TRUE);   // AlwaysFight
    SET_PED_COMBAT_ATTRIBUTES(t, 8,   FALSE);  // AlwaysFlee
    SET_PED_COMBAT_ATTRIBUTES(t, 15,  FALSE);  // CanBeOverwhelmed
    SET_PED_COMBAT_ATTRIBUTES(t, 16,  TRUE);   // CanCharge
    SET_PED_COMBAT_ATTRIBUTES(t, 17,  TRUE);   // CanChaseTargetOnFoot
    SET_PED_COMBAT_ATTRIBUTES(t, 23,  TRUE);   // CanFightArmedPedsWhenNotArmed
    SET_PED_COMBAT_ATTRIBUTES(t, 36,  TRUE);   // DisableAllRandomsFlee
    SET_PED_COMBAT_ATTRIBUTES(t, 38,  TRUE);   // DisableBulletReactions
    SET_PED_COMBAT_ATTRIBUTES(t, 42,  TRUE);   // DisableEntryReactions
    SET_PED_COMBAT_ATTRIBUTES(t, 43,  TRUE);   // DisableFleeFromCombat
    SET_PED_COMBAT_ATTRIBUTES(t, 48,  TRUE);   // DisablePinnedDown
    SET_PED_COMBAT_ATTRIBUTES(t, 50,  TRUE);   // DisableReactToBuddyShot
    SET_PED_COMBAT_ATTRIBUTES(t, 54,  TRUE);   // DisableSeekDueToLineOfSight
    SET_PED_COMBAT_ATTRIBUTES(t, 64,  FALSE);  // FleeIfVehicleDamaged
    SET_PED_COMBAT_ATTRIBUTES(t, 65,  FALSE);  // FleeWhilstInVehicle
    SET_PED_COMBAT_ATTRIBUTES(t, 76,  FALSE);  // MaintainMinDistanceToTarget
    SET_PED_COMBAT_ATTRIBUTES(t, 90,  FALSE);  // QuitWhenTargetFleesInteractionFight
    SET_PED_COMBAT_ATTRIBUTES(t, 102, FALSE);  // UseCover
    SET_PED_COMBAT_ATTRIBUTES(t, 122, FALSE);  // FleeIfAnyPassengerDamagedByTarget
    SET_PED_COMBAT_ATTRIBUTES(t, 123, FALSE);  // WaitToFleeUntilSiege
    SET_PED_COMBAT_ATTRIBUTES(t, 124, FALSE);  // WaitToFleeUntilBreach
    SET_PED_COMBAT_ATTRIBUTES(t, 134, FALSE);  // AllowPickupBetterWeapons
    SET_PED_COMBAT_ATTRIBUTES(t, 141, TRUE);   // DisableFleeFromMeleeArmedTargetIfNotMeleeArmed
    SET_PED_COMBAT_ATTRIBUTES(t, 144, FALSE);  // AllowFleeAsAmbientBoatOwner
    SET_PED_COMBAT_ATTRIBUTES(t, 145, FALSE);  // FleeIfAmbientAndInDifferentInteriorThanTarget
    SET_PED_COMBAT_ATTRIBUTES(t, 161, FALSE);  // IntimidatedWhenDisarmed

    // Verified 1.0.2.1 CombatFloats:
    SET_COMBAT_FLOAT(t, 7,  0.0f);   // BulletReactionChance
    SET_COMBAT_FLOAT(t, 8,  0.0f);   // ChanceOfLastManFleeFromCombat
    SET_COMBAT_FLOAT(t, 12, 0.0f);   // DisarmWhenShotChance
    SET_COMBAT_FLOAT(t, 44, 0.0f);   // MinimumDistanceToTarget
    SET_COMBAT_FLOAT(t, 69, 0.0f);   // StumbleOnShotAtChance

    SET_PED_TARGET_LOSS_RESPONSE(t, 1);  // NeverLoseTarget
    SET_PED_COMBAT_MOVEMENT(t, 2);       // WillAdvance
    SET_PED_COMBAT_RANGE(t, 0);          // Near (close melee)
    SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(t, TRUE);
}

static bool isBadWaveGroup(Hash g) {
    for (const Hash bad : g_badWaveGroups)
        if (bad != 0 && bad == g) return true;
    return false;
}

static void rememberBadWaveGroup(Hash g) {
    if (g == 0 || g == g_goodWaveGroup || isBadWaveGroup(g)) return;
    g_badWaveGroups[g_badWaveGroupCount++ % 8] = g;
}

static bool ensureFightGroup() {
    if (g_fightGroup != 0) return true;
    Hash group = 0;
    if (!PED::ADD_RELATIONSHIP_GROUP(static_cast<int>(joaat("FIGHTCLUB_CHALLENGERS")), reinterpret_cast<Any>(&group)) || !group) {
        logLine("FightClub: could not create private challenger relationship group");
        return false;
    }
    g_fightGroup = group;
    g_goodWaveGroup = group;
    return true;
}

static bool setupFighter(Fighter& f, const Ped& me, int tier, Hash waveGroup, Hash myGroup) {
    f.ability = tierAbility(tier);
    f.maxHp = tierHealth(tier);
    f.prevHp = f.maxHp;
    const int accuracy = tierAccuracy(tier);

    SET_ENTITY_AS_MISSION_ENTITY(f.ped, TRUE, TRUE);
    SET_ENTITY_CAN_BE_DAMAGED(f.ped, TRUE);
    _SET_PED_LAW_BEHAVIOUR(f.ped, 0);  // strip any law/police/crime-reporting flags
    SET_PED_MAX_HEALTH(f.ped, f.maxHp);
    SET_ENTITY_HEALTH(f.ped, f.maxHp, Ped{}, FALSE, FALSE);
    SET_PED_COMBAT_ABILITY(f.ped, f.ability);
    SET_PED_ACCURACY(f.ped, accuracy);

    // Put every fighter in this wave on the same side so they team up on you
    // instead of punching each other.
    const Hash ownGroup = GET_PED_RELATIONSHIP_GROUP_HASH(f.ped);
    if (waveGroup != 0 && waveGroup != myGroup) {
        SET_PED_RELATIONSHIP_GROUP_HASH(f.ped, waveGroup);
    }
    const Hash hisGroup = GET_PED_RELATIONSHIP_GROUP_HASH(f.ped);
    if (!g_fightGroup || hisGroup != g_fightGroup) {
        logLine("FightClub: challenger did not enter the private group; refusing to change ambient relationships");
        return false;
    }
    // The game resets peds to their model's default group: it must not be the model's own.
    SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(f.ped, hisGroup);
    SET_RELATIONSHIP_BETWEEN_GROUPS(0, hisGroup, hisGroup);   // Companion with fellow challengers
    SET_RELATIONSHIP_BETWEEN_GROUPS(5, hisGroup, myGroup);    // Hate player
    SET_RELATIONSHIP_BETWEEN_GROUPS(5, myGroup, hisGroup);
    f.ownGroup = ownGroup;
    f.group = hisGroup;

    // Randomized melee weapons (18% at tier 1 .. 45% cap).
    f.melee = false;
    f.everHeldMelee = false;
    f.disarmedOnce = false;
    f.disarmShieldUntil = 0;
    f.postDisarmHp = (f.maxHp * 60) / 100;
    f.meleeHash = 0;
    f.meleeName = nullptr;
    const int meleeChance = 10 + tier * 7 > 45 ? 45 : 10 + tier * 7;
    if (rand() % 100 < meleeChance) {
        const MeleeSpec& w = kMeleeWeapons[rand() % (sizeof(kMeleeWeapons) / sizeof(kMeleeWeapons[0]))];
        if (giveWeapon(f.ped, w.hash)) {
            SET_CURRENT_PED_WEAPON(f.ped, w.hash, TRUE, 0, FALSE, FALSE, 0);
            f.melee = true;
            f.meleeHash = w.hash;
            f.meleeName = w.name;
        }
    }
    if (!f.melee) {
        // Strip any ambient firearm on spawn, leaving fists (or melee if any).
        const uint32_t sw = currentWeapon(f.ped);
        if (sw != 0 && sw != kUnarmedSpec && IS_WEAPON_MELEE_WEAPON(sw) == FALSE) {
            SET_CURRENT_PED_WEAPON(f.ped, kUnarmedSpec, TRUE, 0, FALSE, FALSE, 0);
            dropAndDeleteWeapon(f.ped);
        }
    }

    // Apply flags before AND after TASK_COMBAT_PED because the combat task
    // reloads default profile attributes when assigned.
    applyCombatFlags(f.ped);
    CLEAR_PED_TASKS_IMMEDIATELY(f.ped, TRUE, FALSE);
    REGISTER_TARGET(f.ped, me, TRUE);
    TASK_COMBAT_PED(f.ped, me, 0, 16, 0, 0);
    SET_PED_KEEP_TASK(f.ped, TRUE);
    applyCombatFlags(f.ped);

    const uint64_t now = GetTickCount64();
    f.canvasAt = 0;
    f.standingDisarmAt = 0;
    f.outAt = 0;
    f.lastRagdollAt = 0;
    f.lastHurtAt = now;
    f.fleeSince = 0;
    f.fleeMoveSince = 0;
    f.farSince = 0;
    f.standZ = 0.0f;
    f.lastRetaskAt = now;
    f.armedFrames = 0;
    f.fleeClears = 0;
    f.retasks = 0;
    f.resides = 0;
    f.disarmTakedown = false;
    f.engaged = false;
    f.down = false;

    char line[224];
    snprintf(line, sizeof line,
             "fighter ready (tier %d): %s | ability %d | %d HP | %s | group %08X (the model's own %08X)",
             tier, f.modelName, f.ability, f.maxHp,
             f.melee && f.meleeName ? f.meleeName : "Fists",
             static_cast<unsigned>(hisGroup), static_cast<unsigned>(ownGroup));
    logLine(line);
    return true;
}

// A challenger that ran off, or that won't come to the player, is swapped for a fresh one: at most
// kMaxReplacementsPerWave times per wave, because a wave where every fighter runs must still end. After
// that, or if nothing can be spawned, the slot is left empty. Either way the one that ran is not scored.
static void replaceFighter(Fighter& f, const Ped& me, const Venue& v, const char* why) {
    char ran[64];
    snprintf(ran, sizeof ran, "%s", f.modelName);
    const Hash myGroup = GET_PED_RELATIONSHIP_GROUP_HASH(me);
    const Hash ranGroup = GET_PED_RELATIONSHIP_GROUP_HASH(f.ped);
    const bool hadFought = f.engaged;
    if (!hadFought) rememberBadWaveGroup(ranGroup);

    // The wave's side: the group a fighter has fought the player from this session, else the group of a
    // fighter of this wave that has.
    Hash waveGroup = g_goodWaveGroup;
    for (int j = 0; j < g_fighterCount && waveGroup == 0; ++j) {
        const Fighter& o = g_fighters[j];
        if (o.ped == f.ped || o.down || o.vacated || !o.engaged || !o.ped.valid() || !DOES_ENTITY_EXIST(o.ped)) continue;
        const Hash g = GET_PED_RELATIONSHIP_GROUP_HASH(o.ped);
        if (g != 0 && g != myGroup && !isBadWaveGroup(g)) waveGroup = g;
    }
    deleteEntity(f.ped);

    const bool replace = g_replacementsThisWave < kMaxReplacementsPerWave;
    Fighter fresh{};
    if (replace && spawnOneChallenger(v, me, 0, 1, &fresh.ped, fresh.modelName, sizeof fresh.modelName) && fresh.ped.valid()) {
        ++g_replacementsThisWave;
        if (!setupFighter(fresh, me, g_ladderTier, waveGroup, myGroup)) {
            deleteEntity(fresh.ped);
            f = Fighter{};
            f.vacated = true;
            return;
        }
        f = fresh;
        char line[256];
        snprintf(line, sizeof line,
                 "challenger %s %s (group %08X, %s) — replaced with %s; the one that ran is not scored",
                 ran, why, static_cast<unsigned>(ranGroup), hadFought ? "had fought" : "never fought",
                 f.modelName);
        logLine(line);
    } else {
        f.ped = Ped{};
        f.vacated = true;
        char line[256];
        snprintf(line, sizeof line, "challenger %s %s (group %08X, %s) — %s; not scored",
                 ran, why, static_cast<unsigned>(ranGroup), hadFought ? "had fought" : "never fought",
                 replace ? "no replacement could be spawned" : "no more replacements this wave, slot left empty");
        logLine(line);
    }
}

static void releaseAllFighters() {
    for (int i = 0; i < g_fighterCount; ++i) {
        if (g_fighters[i].ped.valid()) {
            if (DOES_ENTITY_EXIST(g_fighters[i].ped))
                SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(g_fighters[i].ped, FALSE);
            deleteEntity(g_fighters[i].ped);
        }
        g_fighters[i] = Fighter{};
    }
    g_fighterCount = 0;
}

static bool spawnWave(const Venue& v, const Ped& me, int tier, int waveNum, int totalWaves) {
    releaseAllFighters();
    if (!ensureFightGroup()) return false;
    const int wantCount = rollWaveFighterCount(tier);
    const Hash myGroup = GET_PED_RELATIONSHIP_GROUP_HASH(me);
    // The group fighters have fought the player from this session; the first wave of a session has none
    // yet and takes the first fighter's own, as long as no fighter has ever run from it.
    Hash waveGroup = g_goodWaveGroup;
    g_replacementsThisWave = 0;

    int spawned = 0;
    for (int i = 0; i < wantCount && spawned < kMaxWaveFighters; ++i) {
        Fighter f{};
        if (spawnOneChallenger(v, me, i, wantCount, &f.ped, f.modelName, sizeof f.modelName) && f.ped.valid()) {
            if (waveGroup == 0) {
                const Hash g = GET_PED_RELATIONSHIP_GROUP_HASH(f.ped);
                if (g != 0 && g != myGroup && !isBadWaveGroup(g)) waveGroup = g;
            }
            g_fighters[spawned++] = f;
        }
    }
    g_fighterCount = spawned;
    if (g_fighterCount == 0) return false;
    if (totalWaves <= 0 && waveNum > g_careerBestSurvivalWave) {
        g_careerBestSurvivalWave = waveNum;
        saveTiers();
    }

    int armedCount = 0;
    const char* firstWeapon = nullptr;
    for (int i = 0; i < g_fighterCount; ++i) {
        if (!setupFighter(g_fighters[i], me, tier, waveGroup, myGroup)) {
            releaseAllFighters();
            return false;
        }
        if (g_fighters[i].melee) {
            ++armedCount;
            if (!firstWeapon) firstWeapon = g_fighters[i].meleeName;
        }
    }
    g_waveAt = GetTickCount64();
    g_waveGameAt = static_cast<uint32_t>(MISC::GET_GAME_TIMER());

    char msg[192];
    if (totalWaves <= 0 && armedCount == 0) {
        snprintf(msg, sizeof msg, "Survival Wave %d: %d %s — fists/melee only for you!",
                 waveNum, g_fighterCount, g_fighterCount == 1 ? "fighter" : "fighters");
    } else if (totalWaves <= 0) {
        snprintf(msg, sizeof msg, "Survival Wave %d: %d fighters (%d armed with melee) — fists/melee only for you!",
                 waveNum, g_fighterCount, armedCount);
    } else if (armedCount == 0) {
        snprintf(msg, sizeof msg, "Wave %d/%d: %d %s — Fists only!",
                 waveNum, totalWaves, g_fighterCount, g_fighterCount == 1 ? "fighter" : "fighters");
    } else if (armedCount == 1 && firstWeapon) {
        snprintf(msg, sizeof msg, "Wave %d/%d: %d %s (1 armed: %s) — you: fists only!",
                 waveNum, totalWaves, g_fighterCount, g_fighterCount == 1 ? "fighter" : "fighters", firstWeapon);
    } else {
        snprintf(msg, sizeof msg, "Wave %d/%d: %d fighters (%d armed with melee!) — you: fists only!",
                 waveNum, totalWaves, g_fighterCount, armedCount);
    }
    logLine(msg);
    return true;
}

static wallet::Result creditPlayerCash(const Ped& me, int64_t amount, int64_t* before, int64_t* after) {
    // Prefer GTA VI's real inventory payment transaction (redraws HUD live & pops +$X).
    wallet::Result r = wallet::credit(me, amount, before, after);
    if (r == wallet::Result::Ok || r == wallet::Result::AtLimit) return r;
    // Fallback to direct wallet stack write if the transaction call isn't ready.
    logLine("wallet: credit tx fallback -> wallet::apply(add)");
    return wallet::apply(false, amount, before, after);
}

static bool refundStake(const Ped& me, const char* reason) {
    if (g_ladderStake <= 0) {
        logLine(reason);
        return true;
    }
    int64_t before = 0, after = 0;
    const wallet::Result r = creditPlayerCash(me, g_ladderStake, &before, &after);
    char line[224];
    snprintf(line, sizeof line, "%s; refund $%lld %s ($%lld -> $%lld)",
             reason, static_cast<long long>(g_ladderStake),
             wallet::text(r), static_cast<long long>(before), static_cast<long long>(after));
    logLine(line);
    if (r != wallet::Result::Ok && r != wallet::Result::AtLimit) {
        notifyPlayer("Fight Club: wager refund failed; the unsettled wager is retained for recovery (see ViceHook.log).");
        return false;
    }
    g_ladderStake = 0;
    return true;
}

static void payLadderVictory(const Ped& me, const char* logPrefix) {
    recordCareerWin();
    const int64_t prize = tierPrize(g_ladderTier);
    const int64_t totalPayout = g_ladderStake + prize;
    int64_t before = 0, after = 0;
    const wallet::Result r = creditPlayerCash(me, totalPayout, &before, &after);
    if (r != wallet::Result::Ok && r != wallet::Result::AtLimit) {
        char line[224];
        snprintf(line, sizeof line,
                 "%s: payout failed (%s); tier %d held; attempting wager-only refund",
                 logPrefix, wallet::text(r), g_ladderTier);
        logLine(line);
        if (refundStake(me, "victory payout failed: wager recovery")) {
            notifyPlayer("Fight Club: you won, but the payout failed; your wager was returned and the tier was not advanced.");
        } else {
            notifyPlayer("Fight Club: you won, but payout and wager recovery failed; the wager is retained for recovery.");
        }
        return;
    }

    const int nextTier = g_ladderTier + 1;
    g_venueTier[g_ladderVenue] = nextTier;
    saveTiers();
    g_ladderStake = 0;

    SHAKE_GAMEPLAY_CAM(0, 0.4f);

    char line[224];
    snprintf(line, sizeof line,
             "%s: tier %d cleared (%d waves, %d fighters down); payout +$%lld wallet %s ($%lld -> $%lld); %s now tier %d",
             logPrefix, g_ladderTier, g_ladderWave, g_ladderTotalBeaten,
             static_cast<long long>(totalPayout), wallet::text(r),
             static_cast<long long>(before), static_cast<long long>(after),
             kVenues[g_ladderVenue].name, nextTier);
    logLine(line);

    if (r == wallet::Result::Ok) {
        snprintf(line, sizeof line, "LADDER CLEARED! +$%lld paid (cash: $%lld -> $%lld) — %s Tier %d!",
                 static_cast<long long>(totalPayout), static_cast<long long>(before),
                 static_cast<long long>(after), kVenues[g_ladderVenue].name, nextTier);
    } else if (r == wallet::Result::AtLimit) {
        snprintf(line, sizeof line, "LADDER CLEARED! Pocket cash at $20,000 cap — %s Tier %d!",
                 kVenues[g_ladderVenue].name, nextTier);
    } else {
        snprintf(line, sizeof line, "LADDER CLEARED — payout failed (%s). Tier %d unlocked.",
                 wallet::text(r), nextTier);
    }
    notifyPlayer(line);
}

// ---- starting a venue challenge (booker -> challenge area) -----------------
static void startVenueLadder(const Ped& me, int venue) {
    if (venue < 0 || venue >= kVenueCount || !kVenues[venue].enabled) return;
    g_survivalMode = false;

    // Never overwrite a wager left pending by a failed payout/refund. Recover
    // it first; the player can start a fresh bout with a second interaction.
    if (g_ladderStake > 0) {
        const int64_t pending = g_ladderStake;
        if (refundStake(me, "recovered outstanding wager before a new bout")) {
            char notice[160];
            snprintf(notice, sizeof notice,
                     "Fight Club: recovered the previous $%lld wager. Press F again to start a new bout.",
                     static_cast<long long>(pending));
            notifyPlayer(notice);
        }
        return;
    }

    const Venue& v = kVenues[venue];
    const int tier = g_venueTier[venue];
    const int64_t requiredWager = tierWager(tier);
    const int64_t prize = tierPrize(tier);
    int64_t pedCash = -1, globalCash = -1;
    wallet::cashOf(me, &pedCash);
    wallet::balance(&globalCash);
    const int64_t cash = playerPocketCash(me);

    char line[224];
    snprintf(line, sizeof line,
             "booker challenge: %s tier %d — cash $%lld (ped=$%lld global=$%lld), required wager $%lld",
             v.name, tier, static_cast<long long>(cash),
             static_cast<long long>(pedCash), static_cast<long long>(globalCash),
             static_cast<long long>(requiredWager));
    logLine(line);

    if (cash < requiredWager || cash < 2) {
        snprintf(line, sizeof line,
                 "Fight Club: %s Tier %d requires $%lld cash on hand (you have $%lld).",
                 v.name, tier, static_cast<long long>(requiredWager),
                 static_cast<long long>(cash < 0 ? 0 : cash));
        logLine(line);
        notifyPlayer(line);
        return;
    }

    const int64_t targetStake = (cash - requiredWager >= 1) ? requiredWager : (cash - 1);
    const int64_t desiredAfter = cash - targetStake;
    int64_t before = 0, after = 0;
    // If we can leave >= $2, set to (desiredAfter - 1) and run a +$1 real game
    // transaction so GTA VI's live on-screen cash counter redraws immediately!
    const bool useHudNudge = desiredAfter >= 2 && wallet::creditSupported();
    const int64_t setTarget = useHudNudge ? (desiredAfter - 1) : desiredAfter;
    const wallet::Result wr = wallet::apply(true, setTarget, &before, &after);
    if (wr != wallet::Result::Ok || after != setTarget) {
        snprintf(line, sizeof line,
                 "Fight Club: wager debit failed (%s; $%lld -> $%lld) — bout not started",
                 wallet::text(wr), static_cast<long long>(before), static_cast<long long>(after));
        logLine(line);
        snprintf(line, sizeof line, "Fight Club: couldn't take $%lld wager (%s).",
                 static_cast<long long>(targetStake), wallet::text(wr));
        notifyPlayer(line);
        return;
    }
    if (useHudNudge) {
        int64_t nb = 0, na = 0;
        if (wallet::credit(me, 1, &nb, &na) == wallet::Result::Ok) {
            after = na;
        } else {
            wallet::apply(true, desiredAfter, &nb, &after);
        }
    }

    g_ladderVenue = venue;
    g_ladderTier = tier;
    g_ladderWave = 0;
    g_ladderTotalWaves = tierWaves(tier);
    g_ladderTotalBeaten = 0;
    g_ladderStake = before - after;

    snprintf(line, sizeof line,
             "venue wager taken: %s tier %d — staked $%lld ($%lld -> $%lld), %d waves, prize $%lld",
             v.name, tier, static_cast<long long>(g_ladderStake),
             static_cast<long long>(before), static_cast<long long>(after),
             g_ladderTotalWaves, static_cast<long long>(prize));
    logLine(line);

    setCopsSuppressed(me, true);

    if (!spawnWave(v, me, tier, 1, g_ladderTotalWaves)) {
        setCopsSuppressed(me, false);
        refundStake(me, "venue ladder aborted: failed to spawn wave 1");
        notifyPlayer("Fight Club: couldn't spawn challengers — wager refunded.");
        toState(State::Cooldown);
        return;
    }

    enforcePlayerFists(me, true);
    toState(State::Fighting);

    SHAKE_GAMEPLAY_CAM(0, 0.8f);
    SET_CONTROL_SHAKE(0, 600, 180);

    snprintf(line, sizeof line,
             "%s Tier %d — %d waves | Wagered $%lld (cash: $%lld) | Win pays +$%lld",
             v.name, tier, g_ladderTotalWaves,
             static_cast<long long>(g_ladderStake),
             static_cast<long long>(after),
             static_cast<long long>(g_ladderStake + prize));
    logLine(line);
    notifyPlayer(line);
}

static void startSurvivalMode(const Ped& me, int venue) {
    if (venue < 0 || venue >= kVenueCount || !kVenues[venue].enabled) return;
    if (g_ladderStake > 0) {
        const int64_t pending = g_ladderStake;
        if (refundStake(me, "recovered outstanding ladder wager before survival mode")) {
            char notice[160];
            snprintf(notice, sizeof notice,
                     "Fight Club: recovered the previous $%lld wager. Press F again to start survival.",
                     static_cast<long long>(pending));
            notifyPlayer(notice);
        }
        return;
    }

    const Venue& v = kVenues[venue];
    g_ladderVenue = venue;
    g_ladderTier = 1;
    g_ladderWave = 0;
    g_ladderTotalWaves = 0; // zero means endless survival
    g_ladderTotalBeaten = 0;
    g_ladderStake = 0;
    g_survivalEarned = 0;
    g_survivalMode = true;

    setCopsSuppressed(me, true);
    if (!spawnWave(v, me, g_ladderTier, 1, 0)) {
        g_survivalMode = false;
        setCopsSuppressed(me, false);
        notifyPlayer("Survival: couldn't spawn the first wave.");
        toState(State::Cooldown);
        return;
    }

    enforcePlayerMeleeOnly(me, true);
    toState(State::Fighting);
    SHAKE_GAMEPLAY_CAM(0, 0.6f);
    SET_CONTROL_SHAKE(0, 450, 140);
    logLine("survival started: no wager; fists and melee only; $100 bonus per wave at tier 1, scaling by tier");
    notifyPlayer("SURVIVAL MODE — endless waves; fists and melee only. Earn a cash bonus each wave; leaving or going down ends the run.");
}

static void paySurvivalWave(const Ped& me) {
    const int64_t bonus = static_cast<int64_t>(100) * (g_ladderTier > 0 ? g_ladderTier : 1);
    int64_t before = 0, after = 0;
    const wallet::Result r = creditPlayerCash(me, bonus, &before, &after);
    char line[192];
    if (r == wallet::Result::Ok || r == wallet::Result::AtLimit) {
        g_survivalEarned += bonus;
        snprintf(line, sizeof line,
                 "Survival: Wave %d cleared — +$%lld bonus (run earned $%lld)",
                 g_ladderWave, static_cast<long long>(bonus),
                 static_cast<long long>(g_survivalEarned));
    } else {
        snprintf(line, sizeof line,
                 "Survival: Wave %d cleared, but the $%lld bonus failed (%s)",
                 g_ladderWave, static_cast<long long>(bonus), wallet::text(r));
        logLine(line);
        notifyPlayer(line);
        return;
    }
    logLine(line);
    notifyPlayer(line);
}

// ---- per-fighter tick during State::Fighting -------------------------------
// Returns true while this fighter is still active in the ring.
// 1 when a venue NPC (booker or host) is flagged fleeing: only for the log, to see whether a scare
// starts with them.
static int hostFleeing(const Ped& h) {
    return h.valid() && DOES_ENTITY_EXIST(h) ? (IS_PED_FLEEING(h) ? 1 : 0) : 0;
}

static bool updateFighter(Fighter& f, const Ped& me, const Venue& v, uint64_t now) {
    if (f.down || f.vacated) return false;
    if (!f.ped.valid() || !DOES_ENTITY_EXIST(f.ped)) {
        // A missing entity is not a knockout. Do not award a win for it.
        f.vacated = true;
        char line[128];
        snprintf(line, sizeof line, "FightClub: challenger %s disappeared without a knockout", f.modelName);
        logLine(line);
        return false;
    }

    const int hp = GET_ENTITY_HEALTH(f.ped);
    const bool dead = IS_ENTITY_DEAD(f.ped) != FALSE;
    const bool nativeKo = WAS_PED_KNOCKED_OUT(f.ped) != FALSE;
    const bool ragdoll = IS_PED_RAGDOLL(f.ped) != FALSE;
    const bool gettingUp = IS_PED_GETTING_UP(f.ped) != FALSE;
    const Vector3 pos = GET_ENTITY_COORDS(f.ped, FALSE);

    // On the canvas: knocked to the ground or getting up from it. A standing ped's origin sits
    // about 1 m above the floor (measured in game: 5.00 over a 3.97 floor); lying down it is at
    // least half a metre lower. The plugin leaves a fighter there alone: clearing its tasks or
    // re-tasking combat stands a downed fighter straight back up, and that is what used to make
    // knockouts look ignored.
    if (ragdoll) f.lastRagdollAt = now;
    const bool downed = ragdoll || gettingUp;   // the game has it on the ground
    const bool low = f.standZ > 0.0f && pos.z < f.standZ - kLyingDrop;
    const bool onCanvas = ragdoll || (low && (downed || now - f.lastRagdollAt < kLyingMemoryMs));
    if (!downed && !onCanvas) f.standZ = pos.z;  // on its feet: follow the floor it stands on

    // Let melee-armed fighters finish drawing their rolled weapon for the first
    // 1.5 s after spawn before tracking whether the player disarmed them.
    const uint32_t curW = currentWeapon(f.ped);
    if (f.melee && !f.everHeldMelee) {
        if (curW == f.meleeHash || (curW != 0 && curW != kUnarmedSpec && IS_WEAPON_MELEE_WEAPON(curW) != FALSE)) {
            f.everHeldMelee = true;
        } else if (now - g_waveAt < 1500) {
            SET_CURRENT_PED_WEAPON(f.ped, f.meleeHash, TRUE, 0, FALSE, FALSE, 0);
        }
    }

    // Disarm survival. GTA VI's disarm counter knocks the weapon out of a standing fighter's hand and
    // 0.8-1.5 s later the same animation lands a finishing hit that knocks the fighter out
    // whatever its health (health crashes to ~10, WAS_PED_KNOCKED_OUT). One absorbed knockout
    // per fighter: it gets back up at ~60% health and keeps fighting with fists. Nothing else is
    // absorbed: a knockdown, or a knockout the player earns after it, always counts. A fighter that
    // loses its weapon as it is knocked down was not disarmed by the counter: it gets back up and
    // brawls with fists, and a knockout the player lands on it down there is earned and counts.
    const bool onFeet = !(downed || onCanvas);
    const bool weaponLost = f.melee && f.everHeldMelee && !isHoldingWeapon(f.ped);
    if (weaponLost && !f.disarmedOnce) {
        f.melee = false;
        f.disarmedOnce = true;
        f.meleeHash = 0;
        f.meleeName = nullptr;
        char line[176];
        if (onFeet) {
            const int floorHp = (f.maxHp * 55) / 100;
            f.postDisarmHp = (f.prevHp > 80 ? f.prevHp : f.maxHp) - 40;  // a fair penalty for being disarmed
            if (f.postDisarmHp < floorHp) f.postDisarmHp = floorHp;
            if (f.postDisarmHp < 95) f.postDisarmHp = 95;
            f.disarmShieldUntil = now + kDisarmShieldMs;
            f.standingDisarmAt = now;
            snprintf(line, sizeof line,
                     "fighter disarmed: %s lost its weapon standing — the counter's finishing hit is absorbed (back up at %d/%d HP)",
                     f.modelName, f.postDisarmHp, f.maxHp);
        } else {
            snprintf(line, sizeof line, "fighter disarmed: %s dropped its weapon going down — continues with fists",
                     f.modelName);
        }
        logLine(line);
    }
    if (f.disarmShieldUntil != 0 && now <= f.disarmShieldUntil && !dead) {
        // The finishing hit: health crashes to knockout level in a single tick.
        if (hp <= kDownHealth && f.prevHp > 2 * kDownHealth) {
            f.disarmShieldUntil = 0;
            SET_ENTITY_HEALTH(f.ped, f.postDisarmHp, Ped{}, FALSE, FALSE);
            CLEAR_PED_TASKS_IMMEDIATELY(f.ped, TRUE, FALSE);
            SET_CURRENT_PED_WEAPON(f.ped, kUnarmedSpec, TRUE, 0, FALSE, FALSE, 0);
            TASK_COMBAT_PED(f.ped, me, 0, 16, 0, 0);
            SET_PED_KEEP_TASK(f.ped, TRUE);
            applyCombatFlags(f.ped);
            f.prevHp = f.postDisarmHp;
            char line[176];
            snprintf(line, sizeof line, "disarm survived: %s took the counter's finishing hit — back up at %d/%d HP, fists",
                     f.modelName, f.postDisarmHp, f.maxHp);
            logLine(line);
            return true;
        }
    }

    // The current stretch on the canvas. One that follows a disarm on the feet within kDisarmTakedownMs
    // is the disarm counter's own takedown: that knockdown never counts, the fighter gets back up and
    // brawls with fists. A fighter back on its feet ends the stretch; one that got up before it counted
    // is logged, to see how long the game keeps a fighter down.
    if (downed || onCanvas) {
        if (f.canvasAt == 0) {
            f.canvasAt = now;
            f.disarmTakedown = f.standingDisarmAt != 0 && now <= f.standingDisarmAt + kDisarmTakedownMs;
        }
    } else if (f.canvasAt != 0) {
        const long long lasted = static_cast<long long>(now - f.canvasAt);
        if (!f.disarmTakedown && lasted >= 500 && hp <= kDownRagdollHealth && hp > kDownHealth) {
            char line[192];
            snprintf(line, sizeof line,
                     "knockdown: %s back on its feet after %lld ms at %d/%d HP (under %lld s: still in the fight)",
                     f.modelName, lasted, hp, f.maxHp, static_cast<long long>(kKeptDownMs / 1000));
            logLine(line);
        }
        if (f.disarmTakedown) f.standingDisarmAt = 0;  // the counter's takedown is spent: the next knockdown counts
        f.canvasAt = 0;
        f.disarmTakedown = false;
    }

    // A fighter is out on the original rules, and only on them: the game's knockout (health 20 or
    // under, or its knockout flag at 35 or under), death, or being kept down while badly hurt: on the
    // canvas for kKeptDownMs at 100 or under. The game drops a knocked-down fighter to a third of its
    // health, so that is any knockdown: the player never has to hit a downed fighter again to make it
    // count, and it is removed as soon as it is back on its feet.
    const bool keptDown = !f.disarmTakedown && (downed || onCanvas) && hp <= kDownRagdollHealth &&
                          f.canvasAt != 0 && now - f.canvasAt >= kKeptDownMs;
    // The knockout flag only ends it at genuinely low health: a latched flag must never end a bout.
    const bool koAtLowHp = nativeKo && hp <= kKoMaxHealth;

    if (dead || hp <= kDownHealth || koAtLowHp || keptDown) {
        f.down = true;
        f.outAt = now;
        char line[192];
        snprintf(line, sizeof line,
                 "fighter down: %s (hp %d/%d, prev %d, dead=%d ko=%d ragdoll=%d kept-down=%d takedown=%d, down %lld ms)",
                 f.modelName, hp, f.maxHp, f.prevHp,
                 dead ? 1 : 0, nativeKo ? 1 : 0, ragdoll ? 1 : 0, keptDown ? 1 : 0,
                 WAS_PED_KILLED_BY_TAKEDOWN(f.ped) ? 1 : 0,
                 static_cast<long long>(f.canvasAt != 0 ? now - f.canvasAt : 0));
        logLine(line);
        return false;
    }

    // Down but not out: leave it to the game's get-up.
    if (downed || onCanvas) {
        f.prevHp = hp;
        return true;
    }

    if (hp < f.prevHp) f.lastHurtAt = now;
    f.prevHp = hp;
    enforceFighterWeapons(f);
    applyCombatFlags(f.ped);

    const bool inCombat = IS_PED_IN_COMBAT(f.ped, me) != FALSE;
    const Vector3 mePos = GET_ENTITY_COORDS(me, FALSE);
    const float fromYou = std::sqrt(dist2DSq(pos.x, pos.y, mePos.x, mePos.y));
    const float speed = GET_ENTITY_SPEED(f.ped);
    const Hash myGroup = GET_PED_RELATIONSHIP_GROUP_HASH(me);

    // First contact: the group this fighter is fighting the player from is a good one, and from now on
    // every wave is put in it.
    if (inCombat && !f.engaged) {
        f.engaged = true;
        const Hash g = GET_PED_RELATIONSHIP_GROUP_HASH(f.ped);
        if (g != 0 && g != myGroup && !isBadWaveGroup(g)) g_goodWaveGroup = g;
    }

    const bool fleeFlag = IS_PED_FLEEING(f.ped) != FALSE;

    // Running for it: out of combat, flagged fleeing and at least at a jog. Won't come: out of combat,
    // flagged, standing well away from the player and not in the brawl. Either for a while, not just
    // for a moment.
    if (!inCombat && fleeFlag && speed >= kFleeSpeed) {
        if (f.fleeMoveSince == 0) f.fleeMoveSince = now;
    } else {
        f.fleeMoveSince = 0;
    }
    if (!inCombat && fleeFlag && fromYou > kFleeFarDist && now - f.lastHurtAt >= kFleeFarHurtFreeMs) {
        if (f.farSince == 0) f.farSince = now;
    } else {
        f.farSince = 0;
    }
    const bool running = f.fleeMoveSince != 0 && now - f.fleeMoveSince >= kFleeMoveMs;
    const bool stayingAway = f.farSince != 0 && now - f.farSince >= kFleeFarMs;

    // A fighter that has never fought the player and runs is, in all likelihood, sitting in one of the
    // groups the game keeps friendly to the player. It is moved into the proven group and started again,
    // twice at most.
    if ((running || stayingAway) && !f.engaged && g_goodWaveGroup != 0 && f.resides < kMaxResides &&
        GET_PED_RELATIONSHIP_GROUP_HASH(f.ped) != g_goodWaveGroup) {
        ++f.resides;
        const Hash ranGroup = GET_PED_RELATIONSHIP_GROUP_HASH(f.ped);
        rememberBadWaveGroup(ranGroup);
        SET_PED_RELATIONSHIP_GROUP_HASH(f.ped, g_goodWaveGroup);
        SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(f.ped, g_goodWaveGroup);
        SET_RELATIONSHIP_BETWEEN_GROUPS(0, g_goodWaveGroup, g_goodWaveGroup);
        SET_RELATIONSHIP_BETWEEN_GROUPS(5, g_goodWaveGroup, myGroup);
        SET_RELATIONSHIP_BETWEEN_GROUPS(5, myGroup, g_goodWaveGroup);
        f.group = g_goodWaveGroup;
        CLEAR_PED_TASKS_IMMEDIATELY(f.ped, TRUE, FALSE);
        REGISTER_TARGET(f.ped, me, TRUE);
        TASK_COMBAT_PED(f.ped, me, 0, 16, 0, 0);
        SET_PED_KEEP_TASK(f.ped, TRUE);
        applyCombatFlags(f.ped);
        f.lastRetaskAt = now;
        f.fleeMoveSince = 0;
        f.farSince = 0;
        char line[224];
        snprintf(line, sizeof line,
                 "challenger %s runs without fighting (group %08X) — moved into group %08X and started again",
                 f.modelName, static_cast<unsigned>(ranGroup), static_cast<unsigned>(g_goodWaveGroup));
        logLine(line);
        return true;
    }

    // Out of the ring for good, or it won't come to the player (the player loses the bout for stepping
    // outside the venue's radius, so it can't be fought out there): swapped for a fresh challenger.
    const float outOfReach = v.radius + 4.0f;
    if (stayingAway || (running && dist2DSq(pos.x, pos.y, v.fx, v.fy) > outOfReach * outOfReach)) {
        replaceFighter(f, me, v, stayingAway ? "wouldn't come to the player" : "ran off");
        return !f.vacated;
    }

    // The game flags a ped under attack as fleeing, and clearing such a ped's task tree snaps it to
    // idle and back: the twitch that looks like a fighter refusing to fight. So the flag alone never
    // clears anything. A fighter out of combat just gets its combat task back. Only one that has
    // been out of combat with the flag up for seconds, without being hurt in that time, has its
    // tasks cleared, and only twice.
    if (inCombat || !fleeFlag || now - f.lastHurtAt < kFleeClearHurtFreeMs) f.fleeSince = 0;
    else if (f.fleeSince == 0) f.fleeSince = now;

    if (!inCombat && now - g_waveAt > kRetaskAtMs && now - f.lastRetaskAt >= kRetaskAtMs) {
        f.lastRetaskAt = now;
        const bool clear = f.fleeSince != 0 && now - f.fleeSince >= kFleeStuckMs && f.fleeClears < kFleeClears;
        if (clear) {
            ++f.fleeClears;
            f.fleeSince = 0;
            CLEAR_PED_TASKS_IMMEDIATELY(f.ped, TRUE, FALSE);
        }
        TASK_COMBAT_PED(f.ped, me, 0, 16, 0, 0);
        SET_PED_KEEP_TASK(f.ped, TRUE);
        applyCombatFlags(f.ped);
        ++f.retasks;
        if (clear || f.retasks <= 3 || fleeFlag) {
            char line[256];
            snprintf(line, sizeof line,
                     "fight: %s out of combat (flee flag %d, %.1f m from you, speed %.1f, group %08X, "
                     "booker/career/survival fleeing %d%d%d) — combat task %s",
                     f.modelName, fleeFlag ? 1 : 0, fromYou, speed,
                     static_cast<unsigned>(GET_PED_RELATIONSHIP_GROUP_HASH(f.ped)),
                     g_ladderVenue >= 0 && g_ladderVenue < kVenueCount ? hostFleeing(g_organizer[g_ladderVenue]) : 0,
                     hostFleeing(g_careerHostPed), hostFleeing(g_survivalHostPed),
                     clear ? "restored after clearing its tasks" : "re-issued");
            logLine(line);
        }
    }

    return true;
}

// A fighter that is out is removed the moment it is on its feet again (it would go on fighting without
// being scored), and at the latest kRemoveDownedMs after it went down: the game leaves a knocked-out ped
// sitting dazed on the ground for seconds, and a body left there only makes the player hit it again.
static void clearDownedFighters(uint64_t now) {
    for (int i = 0; i < g_fighterCount; ++i) {
        Fighter& f = g_fighters[i];
        if (!f.down || !f.ped.valid() || !DOES_ENTITY_EXIST(f.ped)) continue;
        const bool stillDown = IS_ENTITY_DEAD(f.ped) || IS_PED_RAGDOLL(f.ped) || IS_PED_GETTING_UP(f.ped);
        const uint64_t wentDown = f.canvasAt != 0 ? f.canvasAt : f.outAt;
        if (stillDown && now - wentDown < kRemoveDownedMs) continue;
        char line[176];
        if (stillDown) {
            snprintf(line, sizeof line, "downed fighter still down %lld ms after it went down: %s — removed",
                     static_cast<long long>(now - wentDown), f.modelName);
        } else {
            snprintf(line, sizeof line, "downed fighter back on its feet: %s — removed", f.modelName);
        }
        logLine(line);
        deleteEntity(f.ped);
    }
}

// Host panels use the same colors and pixel based layout as Rampages' HUD.
namespace hostHud {
constexpr uint32_t ink = 0x101122F5u, bar = 0x22243BF8u, line = 0x3C3D57FFu;
constexpr uint32_t white = 0xFFF9F2FFu, muted = 0xC2C5DAFFu;
struct Bounds { float x, y, w, h; };
struct Frame {
    float aspect = 16.0f / 9.0f, scale = 1.0f / 1080.0f;
    Bounds used[kVenueCount + 2]{};
    int count = 0;
    Frame() {
        static float cachedAspect = 16.0f / 9.0f;
        static uint64_t nextCheck = 0;
        const uint64_t now = GetTickCount64();
        if (now >= nextCheck) {
            nextCheck = now + 1000;
            HWND window = GetForegroundWindow();
            DWORD pid = 0;
            RECT r{};
            if (window && GetWindowThreadProcessId(window, &pid) && pid == GetCurrentProcessId() &&
                GetClientRect(window, &r) && r.right > 0 && r.bottom > 0)
                cachedAspect = float(r.right) / float(r.bottom);
        }
        aspect = cachedAspect;
        scale = (std::min)(1.0f / 1080.0f, aspect / 460.0f);
    }
    bool overlaps(const Bounds& a) const {
        for (int i = 0; i < count; ++i) {
            const Bounds& b = used[i];
            if (a.x < b.x + b.w + .004f && a.x + a.w + .004f > b.x &&
                a.y < b.y + b.h + .004f && a.y + a.h + .004f > b.y) return true;
        }
        return false;
    }
};
struct Panel {
    Bounds b{};
    float scale = 0, aspect = 1;
    uint32_t accent = 0;
    bool valid = false;
    float px(float n) const { return n * scale / aspect; }
    void rect(float x, float y, float w, float h, uint32_t color) const {
        drawRect(b.x + px(x), b.y + y * scale, px(w), h * scale, color);
    }
    void text(const char* s, float x, float y, float size, uint32_t color, int align = 0) const {
        drawText(s, b.x + px(x), b.y + y * scale, size * scale, color, align);
    }
    Panel(Frame& frame, const Ped& host, const Vector3& player, const char* title,
          const char* tag, uint32_t color, float height) : scale(frame.scale), aspect(frame.aspect), accent(color) {
        if (!host.valid() || !DOES_ENTITY_EXIST(host) || !ENTITY::IS_ENTITY_ON_SCREEN(host)) return;
        Vector3 pos = GET_ENTITY_COORDS(host, FALSE);
        const float dz = pos.z - player.z;
        if (dist2DSq(pos.x, pos.y, player.x, player.y) + dz * dz > 18.0f * 18.0f) return;
        pos.z += 1.3f;
        float x = 0, y = 0;
        if (!GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(pos, reinterpret_cast<Any>(&x), reinterpret_cast<Any>(&y)) ||
            x < 0 || x > 1 || y < 0 || y > 1) return;
        const float w = px(300), h = height * scale;
        b = { (std::clamp)(x - w * .5f, .012f, .988f - w), (std::max)(.012f, y - .01f - h), w, h };
        // Move overlapping panels upward, then sideways if the top edge is reached.
        for (int attempt = 0; frame.overlaps(b) && attempt < kVenueCount + 2; ++attempt) {
            if (b.y - h - .006f >= .012f) b.y -= h + .006f;
            else {
                const float right = b.x + w + .006f, left = b.x - w - .006f;
                b.x = right + w <= .988f ? right : (std::max)(.012f, left);
                b.y = .012f;
            }
        }
        if (frame.overlaps(b) || b.y + h > .988f || frame.count >= kVenueCount + 2) return;
        frame.used[frame.count++] = b;
        valid = true;
        rect(3, 5, 300, height, 0x070815AAu);
        rect(0, 0, 300, height, ink);
        rect(0, 0, 300, 4, accent);
        rect(0, 4, 300, 34, bar);
        text(title, 14, 10, 20, accent);
        text(tag, 286, 12, 15, white, 2);
    }
    void row(float y, const char* label, const char* value) const {
        text(label, 14, y, 18, muted);
        text(value, 286, y - 1, 20, white, 2);
    }
    void key(float y, const char* action, bool isNearby) const {
        rect(14, y, 272, 1, line);
        if (isNearby) {
            rect(14, y + 6, 24, 22, accent);
            text("F", 26, y + 7, 17, ink, 1);
            text(action, 48, y + 7, 18, white);
        } else text("Move closer to interact", 14, y + 7, 17, muted);
    }
};
}  // namespace hostHud

static void drawHostNameplates(const Ped& me) {
    if (g_state != State::Idle || !CAM::IS_SCREEN_FADED_IN()) return;
    const Vector3 player = GET_ENTITY_COORDS(me, FALSE);
    hostHud::Frame frame;
    char value[64];
    const bool expanded = GetTickCount64() < g_careerExpandedUntil;
    hostHud::Panel career(frame, g_careerHostPed, player, "FIGHT CLUB", "CAREER", 0x70A7FFFFu, expanded ? 202 : 178);
    if (career.valid) {
        snprintf(value, sizeof value, "%llu / %llu", static_cast<unsigned long long>(g_careerWins),
                 static_cast<unsigned long long>(g_careerLosses));
        career.row(46, "Wins / Losses", value);
        snprintf(value, sizeof value, "%llu", static_cast<unsigned long long>(g_careerKnockouts));
        career.row(70, "Knockouts", value);
        snprintf(value, sizeof value, "%d", g_careerBestTier);
        career.row(94, "Best tier", value);
        snprintf(value, sizeof value, "%d", g_careerBestSurvivalWave);
        career.row(118, "Best survival wave", value);
        if (expanded) {
            const double total = double(g_careerWins) + double(g_careerLosses);
            snprintf(value, sizeof value, "%.1f%%", total ? 100.0 * double(g_careerWins) / total : 0.0);
            career.row(142, "Win rate", value);
        }
        career.key(expanded ? 168 : 144, "View career details", distanceToFeatureHost(me, g_careerHostPed, kCareerHost) <= kHostInteractDist);
    }
    hostHud::Panel survival(frame, g_survivalHostPed, player, "FIGHT CLUB", "SURVIVAL", 0xE65B83FFu, 130);
    if (survival.valid) {
        survival.row(46, "Format", "Endless waves");
        snprintf(value, sizeof value, "%d", g_careerBestSurvivalWave);
        survival.row(70, "Best wave", value);
        survival.key(96, "Start survival", distanceToFeatureHost(me, g_survivalHostPed, kSurvivalHost) <= kHostInteractDist);
    }
    for (int i = 0; i < kVenueCount; ++i) {
        hostHud::Panel booker(frame, g_organizer[i], player, "FIGHT CLUB", "BOOKER", 0xF5B942FFu, 154);
        if (!booker.valid) continue;
        const int tier = g_venueTier[i];
        snprintf(value, sizeof value, "%d", tier);
        booker.row(46, "Current tier", value);
        snprintf(value, sizeof value, "$%lld", static_cast<long long>(tierWager(tier)));
        booker.row(70, "Wager", value);
        snprintf(value, sizeof value, "$%lld", static_cast<long long>(tierPrize(tier)));
        booker.row(94, "Prize", value);
        booker.key(120, "Start bout", distanceToBooker(me, i) <= kBookerInteractDist);
    }
}

static uint32_t hudAlpha(uint32_t color, float opacity) {
    return (color & 0xFFFFFF00u) | static_cast<uint32_t>((color & 255u) * opacity);
}

// The game timer stops while the pause menu holds the game. ViceHook's
// drawing queue is cleared every frame, so skipping draws hides the overlay.
static bool hudCanDraw() {
    static int lastGameTime = 0;
    static uint64_t lastAdvanceAt = 0;
    const uint64_t now = GetTickCount64();
    const int gameTime = MISC::GET_GAME_TIMER();
    if (!lastAdvanceAt || gameTime != lastGameTime) {
        lastGameTime = gameTime;
        lastAdvanceAt = now;
    }
    if (now - lastAdvanceAt > 150 || (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) return false;
    return CAM::IS_SCREEN_FADED_IN() != FALSE;
}

static void drawHudNotices() {
    const uint64_t now = GetTickCount64();
    for (int i = 0; i < g_noticeCount;) {
        if (now >= g_notices[i].until) {
            for (int j = i + 1; j < g_noticeCount; ++j) g_notices[j - 1] = g_notices[j];
            --g_noticeCount;
        } else ++i;
    }
    hostHud::Frame frame;
    const float s = frame.scale, w = 382.0f * s / frame.aspect;
    const float x = .976f - w;
    float y = .23f;
    for (int i = g_noticeCount - 1; i >= 0; --i) {
        const HudNotice& n = g_notices[i];
        const float opacity = (std::min)(1.0f, float(n.until - now) / 500.0f);
        const float h = (38.0f + 21.0f * n.lineCount + 10.0f) * s;
        drawRect(x + 3 * s / frame.aspect, y + 4 * s, w, h, hudAlpha(0x070815AAu, opacity));
        drawRect(x, y, w, h, hudAlpha(hostHud::ink, opacity));
        drawRect(x, y, w, 3 * s, hudAlpha(n.accent, opacity));
        drawRect(x, y + 3 * s, w, 31 * s, hudAlpha(hostHud::bar, opacity));
        drawText(n.title, x + 14 * s / frame.aspect, y + 8 * s, 17 * s, hudAlpha(n.accent, opacity), 0);
        for (int j = 0; j < n.lineCount; ++j)
            drawText(n.lines[j], x + 14 * s / frame.aspect, y + (39 + j * 21) * s,
                     16 * s, hudAlpha(hostHud::white, opacity), 0);
        y += h + 7 * s;
    }
}

static void drawFightHud(const Ped& me) {
    if (g_state != State::Fighting) return;
    hostHud::Frame frame;
    const float s = frame.scale, sx = s / frame.aspect;
    const uint32_t accent = g_survivalMode ? 0xE65B83FFu : 0xF5B942FFu;
    int remaining = 0;
    for (int i = 0; i < g_fighterCount; ++i)
        if (g_fighters[i].ped.valid() && !g_fighters[i].down && !g_fighters[i].vacated) ++remaining;

    const float x = .025f, y = .105f, w = 300 * sx, h = 172 * s;
    auto rect = [&](float u, float v, float rw, float rh, uint32_t c) {
        drawRect(x + u * sx, y + v * s, rw * sx, rh * s, c);
    };
    auto text = [&](const char* t, float u, float v, float size, uint32_t c, int align = 0) {
        drawText(t, x + u * sx, y + v * s, size * s, c, align);
    };
    drawRect(x + 3 * sx, y + 5 * s, w, h, 0x070815AAu);
    rect(0, 0, 300, 172, hostHud::ink);
    rect(0, 0, 300, 4, accent);
    rect(0, 4, 300, 34, hostHud::bar);
    text("FIGHT CLUB", 14, 10, 20, accent);
    text(g_survivalMode ? "SURVIVAL" : "LADDER", 286, 12, 15, hostHud::white, 2);
    char value[48];
    auto row = [&](float v, const char* label, const char* val) {
        text(label, 14, v, 18, hostHud::muted);
        text(val, 286, v - 1, 20, hostHud::white, 2);
    };
    if (g_survivalMode) snprintf(value, sizeof value, "%d", g_ladderWave + 1);
    else snprintf(value, sizeof value, "%d / %d", g_ladderWave + 1, g_ladderTotalWaves);
    row(46, "Wave", value);
    snprintf(value, sizeof value, "%d", remaining);
    row(70, "Fighters left", value);
    snprintf(value, sizeof value, "$%lld", static_cast<long long>(g_survivalMode ? g_survivalEarned : g_ladderStake));
    row(94, g_survivalMode ? "Run earnings" : "Wagered", value);
    if (!g_survivalMode) {
        snprintf(value, sizeof value, "$%lld", static_cast<long long>(g_ladderStake + tierPrize(g_ladderTier)));
        row(118, "Total payout", value);
    } else {
        snprintf(value, sizeof value, "%d", g_ladderTier);
        row(118, "Tier", value);
    }
    rect(14, 143, 272, 1, hostHud::line);
    text("PLAYER RULES", 14, 149, 15, hostHud::muted);
    text(g_survivalMode ? "FISTS + MELEE" : "FISTS ONLY", 286, 148, 17, accent, 2);

    const Vector3 player = GET_ENTITY_COORDS(me, FALSE);
    for (int i = 0; i < g_fighterCount; ++i) {
        const Fighter& f = g_fighters[i];
        if (f.down || f.vacated || !f.ped.valid() || !DOES_ENTITY_EXIST(f.ped) ||
            !ENTITY::IS_ENTITY_ON_SCREEN(f.ped)) continue;
        Vector3 pos = GET_ENTITY_COORDS(f.ped, FALSE);
        const float dz = pos.z - player.z;
        if (dist2DSq(pos.x, pos.y, player.x, player.y) + dz * dz > 35.0f * 35.0f) continue;
        pos.z += 1.25f;
        float cx = 0, cy = 0;
        if (!GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(pos, reinterpret_cast<Any>(&cx), reinterpret_cast<Any>(&cy))) continue;
        const float bw = 126 * sx, bh = 28 * s;
        const float bx = cx - bw * .5f, by = cy - bh;
        if (bx < .01f || bx + bw > .99f || by < .01f || cy > .99f) continue;
        const int hp = (std::clamp)(GET_ENTITY_HEALTH(f.ped), 0, (std::max)(1, f.maxHp));
        const float fraction = float(hp) / float((std::max)(1, f.maxHp));
        drawRect(bx, by, bw, bh, 0x101122E8u);
        char name[32];
        snprintf(name, sizeof name, "CHALLENGER %02d", i + 1);
        drawText(name, cx, by + 2 * s, 13 * s, hostHud::white, 1);
        drawRect(bx + 5 * sx, by + 19 * s, bw - 10 * sx, 5 * s, hostHud::line);
        if (fraction > 0) drawRect(bx + 5 * sx, by + 19 * s, (bw - 10 * sx) * fraction, 5 * s,
                                  fraction < .3f ? 0xFF715CFFu : 0x51E6D3FFu);
    }
}

// ---- main script fiber -----------------------------------------------------
static void ScriptMain() {
    // Seed rand() ON THIS THREAD (MSVC's CRT rand seed is thread-local!).
    srand(static_cast<unsigned>(GetTickCount64() ^ (static_cast<uint64_t>(GetCurrentProcessId()) * 2654435761ull)));
    loadTiers();
    logLine("FightClub: script fiber up — arena booker, career and survival hosts, map marker, 1-6 ped waves, no cops");

    bool startupCleanupDone = false;
    uint64_t nextUpdateAt = 0;

    for (;;) {
        const Ped me = GET_PLAYER_PED(-1);
        if (!me.valid()) {
            g_challenge = 0;
            WAIT(500);
            continue;
        }

        if (hudCanDraw()) {
            drawHostNameplates(me);
            drawFightHud(me);
            drawHudNotices();
        }
        const uint64_t frameTime = GetTickCount64();
        if (g_state != State::Fighting && frameTime < nextUpdateAt) {
            WAIT(0);
            continue;
        }
        nextUpdateAt = frameTime + 120;

        if (!startupCleanupDone) {
            startupCleanupDone = true;
            cleanupSessionLeftovers();
            ensureVenueBlips();
            g_lastBlipSyncAt = GetTickCount64();
        }

        const uint64_t now = GetTickCount64();
        if (now - g_lastBlipSyncAt >= 2000) {
            g_lastBlipSyncAt = now;
            ensureVenueBlips();
        }
        seatVenueNpcs();  // freezes the booker and hosts once each stands on the floor

        if (g_state == State::Idle) {
            if (g_copsSuppressed) setCopsSuppressed(me, false);
            const int venue = venueAt(me);
            const bool inVeh = IS_PED_IN_ANY_VEHICLE(me, TRUE, FALSE, FALSE) != FALSE;

            if (venue >= 0) {
                if (g_activeVenue != venue) {
                    g_activeVenue = venue;
                    g_bookerPrompted = false;
                    g_careerPrompted = false;
                    g_survivalPrompted = false;
                    ensureOrganizer(venue, kVenues[venue]);
                    g_lastHostEnsureAt = 0;
                } else if (!g_organizer[venue].valid() || !DOES_ENTITY_EXIST(g_organizer[venue]) ||
                           IS_ENTITY_DEAD(g_organizer[venue])) {
                    ensureOrganizer(venue, kVenues[venue]);
                }
                if (now - g_lastHostEnsureAt >= 5000) {
                    g_lastHostEnsureAt = now;
                    ensureFeatureHosts();
                }

                // Inside the venue ring on foot: keep the player holstered to fists.
                if (fistsOnly() && !inVeh) enforcePlayerFists(me, false);

                const float bDist = distanceToBooker(me, venue);
                const float careerDist = distanceToFeatureHost(me, g_careerHostPed, kCareerHost);
                const float survivalDist = distanceToFeatureHost(me, g_survivalHostPed, kSurvivalHost);
                // Facing. The two hosts hold a fixed heading toward the ring. The booker turns to
                // face the player inside kBookerFaceDist and turns back to the ring when the
                // player leaves, so the three always face the same way. A raw heading write is
                // ignored while his long stand-still task is active, so each write is followed
                // by a fresh stand-still task.
                if (g_organizer[venue].valid() && DOES_ENTITY_EXIST(g_organizer[venue])) {
                    const Vector3 bookerPos = GET_ENTITY_COORDS(g_organizer[venue], FALSE);
                    const bool turning = g_bookerTurnCompleteAt[venue] != 0;
                    const bool turnDone = turning && now >= g_bookerTurnCompleteAt[venue];
                    const bool facePlayer = bDist <= kBookerFaceDist || turnDone;
                    float desired = headingToward(bookerPos.x, bookerPos.y, kVenues[venue].fx, kVenues[venue].fy);
                    if (facePlayer) {
                        const Vector3 playerPos = GET_ENTITY_COORDS(me, FALSE);
                        desired = headingToward(bookerPos.x, bookerPos.y, playerPos.x, playerPos.y);
                    }
                    if (turnDone) {
                        // The turn task has played out: lock in the heading it reached.
                        SET_ENTITY_HEADING(g_organizer[venue], desired);
                        TASK_STAND_STILL(g_organizer[venue], 3'600'000);
                        g_bookerTurnCompleteAt[venue] = 0;
                    } else if (!turning && now - g_bookerLastTurnAt[venue] >= 1000 &&
                               headingDifference(GET_ENTITY_HEADING(g_organizer[venue]), desired) >
                                   kTurnToleranceRad) {
                        if (bDist <= kBookerFaceDist) {
                            TASK_TURN_PED_TO_FACE_ENTITY(g_organizer[venue], me, 800,
                                                         0.0f, 0.0f, 0.0f);
                            g_bookerTurnCompleteAt[venue] = now + 900;
                        } else {
                            SET_ENTITY_HEADING(g_organizer[venue], desired);
                            TASK_STAND_STILL(g_organizer[venue], 3'600'000);
                        }
                        g_bookerLastTurnAt[venue] = now;
                    }
                }
                if (g_challenge) {
                    g_challenge = 0;
                    if (!inVeh) {
                        if (survivalDist <= kHostInteractDist) {
                            g_survivalPrompted = false;
                            startSurvivalMode(me, venue);
                        } else if (careerDist <= kHostInteractDist) {
                            g_careerPrompted = false;
                            showCareerRecord();
                        } else if (bDist <= kBookerInteractDist || (bDist <= 6.0f && isTargetingBooker(venue))) {
                            startVenueLadder(me, venue);
                        } else if (now - g_lastHintAt >= 4000) {
                            g_lastHintAt = now;
                            char hint[160];
                            snprintf(hint, sizeof hint,
                                     "Fight Club: walk up to the %s booker and press F (Tier %d).",
                                     kVenues[venue].name, g_venueTier[venue]);
                            notifyPlayer(hint);
                        }
                    }
                }
            } else {
                if (g_activeVenue >= 0) {
                    g_activeVenue = -1;
                    g_bookerPrompted = false;
                    g_careerPrompted = false;
                    g_survivalPrompted = false;
                }
                g_challenge = 0;
            }
        }
        else if (g_state == State::Fighting) {
            setCopsSuppressed(me, true);
            if (g_survivalMode) enforcePlayerMeleeOnly(me, true);
            else enforcePlayerFists(me, true);

            const bool meDown = IS_ENTITY_DEAD(me) != FALSE;
            const Vector3 playerPos = GET_ENTITY_COORDS(me, FALSE);
            if (meDown) {
                const bool survival = g_survivalMode;
                const int endedWave = g_ladderWave + 1;
                recordCareerLoss();
                const int64_t lost = g_ladderStake;
                g_ladderStake = 0;
                g_venueTier[g_ladderVenue] = 1;
                saveTiers();
                const int64_t remCash = playerPocketCash(me);
                char result[192];
                if (survival) {
                    snprintf(result, sizeof result,
                             "Survival ended on Wave %d — earned $%lld; %s reset to Tier 1.",
                             endedWave, static_cast<long long>(g_survivalEarned), kVenues[g_ladderVenue].name);
                } else {
                    snprintf(result, sizeof result,
                             "You went down — lost $%lld wager (cash: $%lld). %s reset to Tier 1.",
                             static_cast<long long>(lost),
                             static_cast<long long>(remCash < 0 ? 0 : remCash),
                             kVenues[g_ladderVenue].name);
                }
                logLine(result);
                notifyPlayer(result);
                g_survivalMode = false;
                releaseAllFighters();
                toState(State::Cooldown);
            }
            else if (g_ladderVenue >= 0 && g_ladderVenue < kVenueCount &&
                     dist2DSq(playerPos.x,
                              playerPos.y,
                              kVenues[g_ladderVenue].fx,
                              kVenues[g_ladderVenue].fy) >
                         kVenues[g_ladderVenue].radius * kVenues[g_ladderVenue].radius) {
                const int venue = g_ladderVenue;
                const bool survival = g_survivalMode;
                const int endedWave = g_ladderWave + 1;
                recordCareerLoss();
                const int64_t lost = g_ladderStake;
                g_ladderStake = 0;
                g_venueTier[venue] = 1;
                saveTiers();
                const int64_t remCash = playerPocketCash(me);
                char result[192];
                if (survival) {
                    snprintf(result, sizeof result,
                             "You left the fight area — survival ended on Wave %d, earned $%lld. %s reset to Tier 1.",
                             endedWave, static_cast<long long>(g_survivalEarned), kVenues[venue].name);
                } else {
                    snprintf(result, sizeof result,
                             "You left the fight area — lost $%lld wager (cash: $%lld). %s reset to Tier 1.",
                             static_cast<long long>(lost),
                             static_cast<long long>(remCash < 0 ? 0 : remCash),
                             kVenues[venue].name);
                }
                logLine(result);
                notifyPlayer(result);
                g_survivalMode = false;
                releaseAllFighters();
                toState(State::Cooldown);
            }
            else if (static_cast<uint32_t>(MISC::GET_GAME_TIMER()) - g_waveGameAt > kWaveTimeoutMs) {
                const bool survival = g_survivalMode;
                logLine("FightClub: wave timed out during active game time; voiding bout");
                const bool refunded = refundStake(me, "void: wave timed out");
                if (survival) {
                    char msg[128];
                    snprintf(msg, sizeof msg, "Survival ended — earned $%lld before the wave timed out.",
                             static_cast<long long>(g_survivalEarned));
                    notifyPlayer(msg);
                } else if (refunded) notifyPlayer("Wave timed out — wager refunded.");
                releaseAllFighters();
                g_survivalMode = false;
                toState(State::Cooldown);
            }
            else {
                int aliveCount = 0;
                const Venue& v = kVenues[g_ladderVenue];
                for (int i = 0; i < g_fighterCount; ++i) {
                    Fighter& fighter = g_fighters[i];
                    const bool wasDown = fighter.down;
                    if (updateFighter(fighter, me, v, now)) {
                        ++aliveCount;
                    } else if (!wasDown && !fighter.vacated) {  // a slot vacated by a runner is no win
                        ++g_ladderTotalBeaten;
                    }
                }
                clearDownedFighters(now);  // one that is out is removed when it's up, or kRemoveDownedMs after it went down

                if (aliveCount == 0) {
                    bool incomplete = false;
                    for (int i = 0; i < g_fighterCount; ++i)
                        if (g_fighters[i].vacated) incomplete = true;
                    if (incomplete) {
                        logLine("FightClub: wave ended with an unscored missing challenger; voiding bout");
                        const bool refunded = refundStake(me, "bout void: incomplete wave");
                        notifyPlayer(refunded ? "Bout voided. A challenger disappeared or left. Wager returned."
                                              : "Bout voided. Wager retained for recovery.");
                        releaseAllFighters();
                        g_survivalMode = false;
                        toState(State::Cooldown);
                        WAIT(0);
                        continue;
                    }
                    ++g_ladderWave;
                    if (g_survivalMode) {
                        paySurvivalWave(me);
                        g_ladderTier = 1 + (g_ladderWave / 2);
                        releaseAllFighters();
                        WAIT(600);
                        if (!spawnWave(v, me, g_ladderTier, g_ladderWave + 1, 0)) {
                            g_survivalMode = false;
                            notifyPlayer("Survival ended: the next wave couldn't spawn. Your earned bonuses are kept.");
                            toState(State::Cooldown);
                        } else {
                            enforcePlayerMeleeOnly(me, true);
                        }
                    } else if (g_ladderWave >= g_ladderTotalWaves) {
                        payLadderVictory(me, "ladder cleared");
                        releaseAllFighters();
                        toState(State::Cooldown);
                    } else {
                        releaseAllFighters();
                        WAIT(600);
                        if (!spawnWave(v, me, g_ladderTier, g_ladderWave + 1, g_ladderTotalWaves)) {
                            releaseAllFighters();
                            const bool refunded = refundStake(me, "next wave failed to spawn; bout aborted");
                            if (refunded)
                                notifyPlayer("Fight Club: the next wave couldn't spawn; your wager was refunded and your tier was unchanged.");
                            else
                                logLine("Fight Club: next-wave abort left wager retained for later recovery");
                            toState(State::Cooldown);
                        } else {
                            enforcePlayerFists(me, true);
                        }
                    }
                }
            }
        }
        else {  // Cooldown
            if (g_copsSuppressed) setCopsSuppressed(me, true);  // keep cops off during post-bout cooldown
            if (now - g_stateAt >= kCooldownMs) {
                setCopsSuppressed(me, false);
                toState(State::Idle);
            }
        }

        if (g_challenge && g_state != State::Idle) g_challenge = 0;
        WAIT(0);
    }
}

// ---- keyboard (script thread; only sets a flag) ----------------------------
static void OnKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    if (key == kFightKey && !wasDownBefore && !isUpNow) {
        g_challenge = 1;
    }
}

static BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        srand(GetTickCount());
        DisableThreadLibraryCalls(module);
        keyboardHandlerRegister(OnKey);
        scriptRegister(module, [](){
        // Some hosts start fibers before the native table is populated.
        // Bound the delay for hosts without this particular timer hash.
        for (int tries=0; tries<120 && !nativeExists(0x582C0998B0981713ull); ++tries)
            scriptWait(0);
        logLine("FightClub: runner preview entering ScriptMain");
        ScriptMain();
    });
    } else if (reason == DLL_PROCESS_DETACH) {
        scriptUnregister(module);
        keyboardHandlerUnregister(OnKey);
    }
    return TRUE;
}
