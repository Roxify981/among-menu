// Among Us (iOS, IL2CPP) menu core: resolves everything BY NAME at runtime through the
// exported il2cpp_* API, so no offsets and no inline hooks (works when sideloaded without JIT).
#include "features.h"
#include <dlfcn.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#ifdef __APPLE__
#include <mach/mach.h>
#include <libkern/OSCacheControl.h>
#include <unistd.h>
extern "C" int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);
#endif

// ---------------------------------------------------------------- il2cpp API
#define API(ret, name, args) typedef ret(*t_##name) args; static t_##name name = nullptr;
API(void *, il2cpp_domain_get, ())
API(void **, il2cpp_domain_get_assemblies, (void *, size_t *))
API(void *, il2cpp_assembly_get_image, (void *))
API(void *, il2cpp_class_from_name, (void *, const char *, const char *))
API(void *, il2cpp_class_get_parent, (void *))
API(void *, il2cpp_class_get_methods, (void *, void **))
API(void *, il2cpp_class_get_field_from_name, (void *, const char *))
API(const char *, il2cpp_method_get_name, (void *))
API(uint32_t, il2cpp_method_get_param_count, (void *))
API(void *, il2cpp_method_get_param, (void *, uint32_t))
API(char *, il2cpp_type_get_name, (void *))
API(size_t, il2cpp_field_get_offset, (void *))
API(void *, il2cpp_field_get_type, (void *))
API(void, il2cpp_field_static_get_value, (void *, void *))
API(void *, il2cpp_string_new, (const char *))
API(uint16_t *, il2cpp_string_chars, (void *))
API(int, il2cpp_string_length, (void *))

static bool loadApi() {
#define LOAD(n) n = (t_##n)dlsym(RTLD_DEFAULT, #n); if (!n) return false;
    LOAD(il2cpp_domain_get) LOAD(il2cpp_domain_get_assemblies) LOAD(il2cpp_assembly_get_image)
    LOAD(il2cpp_class_from_name) LOAD(il2cpp_class_get_parent) LOAD(il2cpp_class_get_methods)
    LOAD(il2cpp_class_get_field_from_name) LOAD(il2cpp_method_get_name)
    LOAD(il2cpp_method_get_param_count) LOAD(il2cpp_method_get_param) LOAD(il2cpp_type_get_name)
    LOAD(il2cpp_field_get_offset) LOAD(il2cpp_field_get_type) LOAD(il2cpp_field_static_get_value)
    LOAD(il2cpp_string_new) LOAD(il2cpp_string_chars) LOAD(il2cpp_string_length)
    return true;
}

// ---------------------------------------------------------------- helpers
static std::string g_status = "starting...";
static void say(const std::string &s) { g_status = s; }

struct V2 { float x, y; };

static void *findClass(const char *ns, const char *name) {
    static std::map<std::string, void *> cache;
    std::string key = std::string(ns) + "." + name;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    void *dom = il2cpp_domain_get();
    size_t n = 0;
    void **as = il2cpp_domain_get_assemblies(dom, &n);
    void *found = nullptr;
    for (size_t i = 0; i < n && !found; i++)
        found = il2cpp_class_from_name(il2cpp_assembly_get_image(as[i]), ns, name);
    cache[key] = found;
    return found;
}

static bool hasStr(const char *hay, const char *needle) { return hay && strstr(hay, needle); }

// find a method by name + arg count (+ optional substring of param type names)
static void *findMethod(void *k, const char *name, int argc, const char *p0 = nullptr, const char *p1 = nullptr) {
    for (void *c = k; c; c = il2cpp_class_get_parent(c)) {
        void *it = nullptr;
        while (void *m = il2cpp_class_get_methods(c, &it)) {
            if (strcmp(il2cpp_method_get_name(m), name) || (int)il2cpp_method_get_param_count(m) != argc) continue;
            bool ok = true;
            const char *want[2] = {p0, p1};
            for (int i = 0; i < 2 && ok; i++) {
                if (!want[i]) continue;
                char *tn = il2cpp_type_get_name(il2cpp_method_get_param(m, i));
                ok = hasStr(tn, want[i]);
                free(tn);
            }
            if (ok) return m;
        }
    }
    return nullptr;
}

template <class R, class... A> static R icall(void *m, void *self, A... a) {
    typedef R (*F)(void *, A..., void *);
    return ((F) * (void **)m)(self, a..., m);
}
template <class R, class... A> static R scall(void *m, A... a) {
    typedef R (*F)(A..., void *);
    return ((F) * (void **)m)(a..., m);
}

static void *fieldInfo(void *k, const char *name) { return il2cpp_class_get_field_from_name(k, name); }
static bool fieldIs(void *k, const char *name, const char *tn) {
    void *fi = fieldInfo(k, name);
    if (!fi) return false;
    char *t = il2cpp_type_get_name(il2cpp_field_get_type(fi));
    bool ok = t && !strcmp(t, tn);
    free(t);
    return ok;
}
template <class T> static T *fp(void *obj, void *k, const char *name) {
    static std::map<std::string, long> cache;
    char key[160];
    snprintf(key, sizeof key, "%p.%s", k, name);
    auto it = cache.find(key);
    long off;
    if (it != cache.end()) off = it->second;
    else {
        void *fi = fieldInfo(k, name);
        off = fi ? (long)il2cpp_field_get_offset(fi) : -1;
        cache[key] = off;
    }
    return (obj && off >= 0) ? (T *)((char *)obj + off) : nullptr;
}
static void *sget(void *k, const char *name) {
    void *fi = fieldInfo(k, name);
    void *out = nullptr;
    if (fi) il2cpp_field_static_get_value(fi, &out);
    return out;
}
static void *singleton(void *k) {
    if (void *v = sget(k, "Instance")) return v;
    if (void *p = il2cpp_class_get_parent(k)) return sget(p, "_instance");
    return nullptr;
}
static std::string str(void *s) {
    if (!s) return "";
    int n = il2cpp_string_length(s);
    uint16_t *c = il2cpp_string_chars(s);
    std::string out;
    for (int i = 0; i < n; i++) {
        uint32_t u = c[i];
        if (u >= 0xD800 && u < 0xDC00 && i + 1 < n) u = 0x10000 + ((u - 0xD800) << 10) + (c[++i] - 0xDC00);
        if (u < 0x80) out += (char)u;
        else if (u < 0x800) { out += (char)(0xC0 | (u >> 6)); out += (char)(0x80 | (u & 63)); }
        else if (u < 0x10000) { out += (char)(0xE0 | (u >> 12)); out += (char)(0x80 | ((u >> 6) & 63)); out += (char)(0x80 | (u & 63)); }
        else { out += (char)(0xF0 | (u >> 18)); out += (char)(0x80 | ((u >> 12) & 63)); out += (char)(0x80 | ((u >> 6) & 63)); out += (char)(0x80 | (u & 63)); }
    }
    return out;
}
// List<T>: _items at 0x10, _size at 0x18; T[] elements start at 0x20
static int listSize(void *l) { return l ? *(int *)((char *)l + 0x18) : 0; }
static void *listAt(void *l, int i) {
    void *arr = *(void **)((char *)l + 0x10);
    return arr ? *(void **)((char *)arr + 0x20 + 8 * i) : nullptr;
}

// ---------------------------------------------------------------- game classes / methods
static struct {
    void *PVA, *ChatC, *PC, *NPI, *HUD, *Ship, *Meeting, *GM, *Phys, *Role, *TMP, *Behaviour, *Camera, *CNT;
    void *pc_get_Data, *pc_SetKillTimer, *pc_set_Visible, *pc_RpcSetRole, *pc_RpcMurder, *pc_CmdReport,
        *pc_RpcCompleteTask, *pc_ScalePlayer, *pc_RpcSetName, *pc_RpcSetColor, *pc_RpcShapeshift,
        *pc_GetTruePosition, *pc_RpcSendChat, *pc_Revive;
    void *npi_get_PlayerName, *ship_RpcUpdate, *ship_Repair, *meet_RpcClose, *gm_RpcEndGame, *gm_get_Instance,
        *chat_SetVisible, *tmp_set_text, *beh_set_enabled, *cam_get_main, *cam_set_ortho, *cnt_RpcSnapTo,
        *task_get_Id, *ship_CloseDoors, *chat_AddChat, *pc_RpcSetHat, *pc_RpcSetVisor, *pc_RpcSetSkin, *pc_RpcSetPet,
        *pc_RpcSetNamePlate, *pc_RpcSetLevel, *pc_RpcProtect, *auc_Kick;
    void *AUC;
    void *PlayerTask;
    bool ready = false;
} G;

static bool tryInit() {
    if (!il2cpp_domain_get && !loadApi()) { say("waiting for il2cpp..."); return false; }
    G.PC = findClass("", "PlayerControl");
    if (!G.PC) { say("waiting for game..."); return false; }
    G.NPI = findClass("", "NetworkedPlayerInfo");
    G.HUD = findClass("", "HudManager");
    G.Ship = findClass("", "ShipStatus");
    G.Meeting = findClass("", "MeetingHud");
    G.GM = findClass("", "GameManager");
    G.Phys = findClass("", "PlayerPhysics");
    G.TMP = findClass("TMPro", "TMP_Text");
    G.Behaviour = findClass("UnityEngine", "Behaviour");
    G.Camera = findClass("UnityEngine", "Camera");
    G.CNT = findClass("", "CustomNetworkTransform");
    G.PlayerTask = findClass("", "PlayerTask");
    G.PVA = findClass("", "PlayerVoteArea");
    G.ChatC = findClass("", "ChatController");

    G.pc_get_Data = findMethod(G.PC, "get_Data", 0);
    G.pc_SetKillTimer = findMethod(G.PC, "SetKillTimer", 1);
    G.pc_set_Visible = findMethod(G.PC, "set_Visible", 1);
    G.pc_RpcSetRole = findMethod(G.PC, "RpcSetRole", 2);
    G.pc_RpcMurder = findMethod(G.PC, "RpcMurderPlayer", 2);
    G.pc_CmdReport = findMethod(G.PC, "CmdReportDeadBody", 1);
    G.pc_RpcCompleteTask = findMethod(G.PC, "RpcCompleteTask", 1);
    G.pc_ScalePlayer = findMethod(G.PC, "ScalePlayer", 2);
    G.pc_RpcSetName = findMethod(G.PC, "RpcSetName", 1);
    G.pc_RpcSetColor = findMethod(G.PC, "RpcSetColor", 1);
    G.pc_RpcShapeshift = findMethod(G.PC, "RpcShapeshift", 2);
    G.pc_GetTruePosition = findMethod(G.PC, "GetTruePosition", 0);
    G.pc_RpcSendChat = findMethod(G.PC, "RpcSendChat", 1);
    G.pc_Revive = findMethod(G.PC, "Revive", 0);
    G.npi_get_PlayerName = G.NPI ? findMethod(G.NPI, "get_PlayerName", 0) : nullptr;
    G.ship_RpcUpdate = G.Ship ? findMethod(G.Ship, "RpcUpdateSystem", 2, "SystemTypes", "Byte") : nullptr;
    G.ship_Repair = G.Ship ? findMethod(G.Ship, "RepairCriticalSabotages", 0) : nullptr;
    G.meet_RpcClose = G.Meeting ? findMethod(G.Meeting, "RpcClose", 0) : nullptr;
    G.gm_RpcEndGame = G.GM ? findMethod(G.GM, "RpcEndGame", 2) : nullptr;
    G.gm_get_Instance = G.GM ? findMethod(G.GM, "get_Instance", 0) : nullptr;
    void *chat = findClass("", "ChatController");
    G.chat_SetVisible = chat ? findMethod(chat, "SetVisible", 1) : nullptr;
    G.tmp_set_text = G.TMP ? findMethod(G.TMP, "set_text", 1) : nullptr;
    G.beh_set_enabled = G.Behaviour ? findMethod(G.Behaviour, "set_enabled", 1) : nullptr;
    G.cam_get_main = G.Camera ? findMethod(G.Camera, "get_main", 0) : nullptr;
    G.cam_set_ortho = G.Camera ? findMethod(G.Camera, "set_orthographicSize", 1) : nullptr;
    G.cnt_RpcSnapTo = G.CNT ? findMethod(G.CNT, "RpcSnapTo", 1) : nullptr;
    G.pc_RpcSetHat = findMethod(G.PC, "RpcSetHat", 1);
    G.pc_RpcSetVisor = findMethod(G.PC, "RpcSetVisor", 1);
    G.pc_RpcSetSkin = findMethod(G.PC, "RpcSetSkin", 1);
    G.pc_RpcSetPet = findMethod(G.PC, "RpcSetPet", 1);
    G.pc_RpcSetNamePlate = findMethod(G.PC, "RpcSetNamePlate", 1);
    G.pc_RpcSetLevel = findMethod(G.PC, "RpcSetLevel", 1);
    G.pc_RpcProtect = findMethod(G.PC, "RpcProtectPlayer", 2);
    G.AUC = findClass("", "AmongUsClient");
    G.auc_Kick = G.AUC ? findMethod(G.AUC, "KickPlayer", 2) : nullptr;
    G.ship_CloseDoors = G.Ship ? findMethod(G.Ship, "RpcCloseDoorsOfType", 1) : nullptr;
    G.chat_AddChat = G.ChatC ? findMethod(G.ChatC, "AddChat", 3) : nullptr;
    G.task_get_Id = G.PlayerTask ? findMethod(G.PlayerTask, "get_Id", 0) : nullptr;

    if (!G.pc_get_Data || !G.NPI) { say("method lookup failed (game version?)"); return false; }
    G.ready = true;
    say("ready");
    return true;
}

// ---------------------------------------------------------------- inline hook (needs JIT)
// Patches the first 16 bytes of a function with: ldr x16,#8 ; br x16 ; <8-byte target>.
// To run the original we restore those bytes, call it, then re-patch (single-threaded use only).
static bool jitOn() {
#ifdef __APPLE__
    uint32_t flags = 0;
    return csops(getpid(), 0 /*CS_OPS_STATUS*/, &flags, sizeof flags) == 0 && (flags & 0x10000000) /*CS_DEBUGGED*/;
#else
    return false;
#endif
}
static bool writeCode(void *dst, const void *src, size_t n) {
#ifdef __APPLE__
    vm_address_t page = (vm_address_t)dst & ~(vm_address_t)(vm_page_size - 1);
    vm_size_t len = (((vm_address_t)dst + n - page) + vm_page_size - 1) & ~(vm_page_size - 1);
    if (vm_protect(mach_task_self(), page, len, FALSE, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) return false;
    memcpy(dst, src, n);
    vm_protect(mach_task_self(), page, len, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    sys_icache_invalidate(dst, n);
    return true;
#else
    (void)dst; (void)src; (void)n;
    return false;
#endif
}
struct Hook { uint8_t *addr = nullptr; uint8_t saved[16], patch[16]; bool on = false; };
static bool hookInstall(Hook &h, void *target, void *replacement) {
    if (!target) return false;
    h.addr = (uint8_t *)target;
    memcpy(h.saved, h.addr, 16);
    uint32_t ins[2] = {0x58000050u, 0xD61F0200u};  // ldr x16,#8 ; br x16
    memcpy(h.patch, ins, 8);
    uint64_t r = (uint64_t)replacement;
    memcpy(h.patch + 8, &r, 8);
    h.on = writeCode(h.addr, h.patch, 16);
    return h.on;
}
template <class R, class... A> static R hookCall(Hook &h, A... a) {
    typedef R (*F)(A...);
    writeCode(h.addr, h.saved, 16);
    R r = ((F)h.addr)(a...);
    writeCode(h.addr, h.patch, 16);
    return r;
}

static bool fGhostChat;
static Hook hAddChat;
static void *localPlayer();
static void *dataOf(void *pc);

// ChatController.AddChat(sourcePlayer, chatText, censor): drops ghost messages when you're alive.
// While the original runs we flag the local player as dead so the check passes.
static bool hk_AddChat(void *self, void *src, void *text, bool censor, void *mi);
static bool installGhostChat() {
    if (hAddChat.on) return true;
    if (!jitOn()) { say("ghost chat needs JIT (not enabled)"); return false; }
    if (!G.chat_AddChat) { say("AddChat not found"); return false; }
    if (!hookInstall(hAddChat, *(void **)G.chat_AddChat, (void *)hk_AddChat)) { say("hook failed (JIT?)"); return false; }
    say("ghost chat hook installed");
    return true;
}

// ---------------------------------------------------------------- game accessors
static void *localPlayer() { return G.PC ? sget(G.PC, "LocalPlayer") : nullptr; }
static void *allPlayers() { return sget(G.PC, "AllPlayerControls"); }
static void *dataOf(void *pc) { return (pc && G.pc_get_Data) ? icall<void *>(G.pc_get_Data, pc) : nullptr; }
static uint8_t playerId(void *pc) { auto p = fp<uint8_t>(pc, G.PC, "PlayerId"); return p ? *p : 255; }
static bool isDead(void *pc) { auto d = dataOf(pc); auto p = fp<bool>(d, G.NPI, "IsDead"); return p && *p; }
static bool isDisc(void *pc) { auto d = dataOf(pc); auto p = fp<bool>(d, G.NPI, "Disconnected"); return p && *p; }
static uint16_t roleOf(void *pc) { auto d = dataOf(pc); auto p = fp<uint16_t>(d, G.NPI, "RoleType"); return p ? *p : 0; }
static std::string nameOf(void *pc) {
    auto d = dataOf(pc);
    return (d && G.npi_get_PlayerName) ? str(icall<void *>(G.npi_get_PlayerName, d)) : "?";
}
static std::vector<void *> players() {
    std::vector<void *> v;
    void *l = allPlayers();
    for (int i = 0; i < listSize(l); i++)
        if (void *p = listAt(l, i)) v.push_back(p);
    return v;
}
static void *playerById(int id) {
    for (void *p : players()) if (playerId(p) == id) return p;
    return nullptr;
}

struct RoleDef { const char *name; uint16_t id; bool imp; };
static const RoleDef ROLES[] = {
    {"Crewmate", 0, false}, {"Impostor", 1, true}, {"Scientist", 2, false}, {"Engineer", 3, false},
    {"Guardian Angel", 4, false}, {"Shapeshifter", 5, true}, {"Crewmate Ghost", 6, false},
    {"Impostor Ghost", 7, true}, {"Noisemaker", 8, false}, {"Phantom", 9, true}, {"Tracker", 10, false},
    {"Detective", 12, false}, {"Viper", 18, true}, {"Judge", 19, false}, {"Spirit Guide", 21, false}};
static const int NROLES = sizeof(ROLES) / sizeof(ROLES[0]);
static const RoleDef *roleDef(uint16_t id) {
    for (auto &r : ROLES) if (r.id == id) return &r;
    return nullptr;
}
static bool isImpRole(uint16_t id) { auto r = roleDef(id); return r && r->imp; }

// ---------------------------------------------------------------- feature state
static bool fVotes, fRoles, fGhosts, fChat, fFullbright, fNoclip, fSpeed, fZoom, fNoCd, fVent, fKillAny, fBigMe, fNoEmerg;
static bool fSpamMeet;
static float g_zoom = 9.0f, g_scale = 2.0f;
static int selRole = 5, selTarget = 0, selColor = 0;
static int g_targetId = -1;
static float g_speed = 3.0f;
static std::vector<int> targetIds;

static bool hk_AddChat(void *self, void *src, void *text, bool censor, void *mi) {
    bool *dead = nullptr;
    bool old = false;
    if (fGhostChat) {
        void *d = dataOf(localPlayer());
        dead = fp<bool>(d, G.NPI, "IsDead");
        if (dead) { old = *dead; *dead = true; }
    }
    bool r = hookCall<bool, void *, void *, void *, bool, void *>(hAddChat, self, src, text, censor, mi);
    if (dead) *dead = old;
    return r;
}
static void *targetPC() { return g_targetId >= 0 ? playerById(g_targetId) : nullptr; }
static void *roleObj(void *pc) {
    auto d = dataOf(pc);
    auto p = fp<void *>(d, G.NPI, "Role");
    return p ? *p : nullptr;
}
static void setFloat(void *obj, const char *name, float v) {
    if (!obj) return;
    void *k = *(void **)obj;  // Il2CppObject: klass is the first field
    if (!fieldIs(k, name, "System.Single")) return;
    if (auto p = fp<float>(obj, k, name)) *p = v;
}
static void setBool(void *obj, const char *name, bool v) {
    if (!obj) return;
    void *k = *(void **)obj;
    if (!fieldIs(k, name, "System.Boolean")) return;
    if (auto p = fp<bool>(obj, k, name)) *p = v;
}

// ---------------------------------------------------------------- actions
static void actSetRole(void *pc, uint16_t role) {
    if (!pc || !G.pc_RpcSetRole) return say("RpcSetRole missing");
    icall<void, uint16_t, bool>(G.pc_RpcSetRole, pc, role, true);
    say(std::string("set role ") + (roleDef(role) ? roleDef(role)->name : "?") + " -> " + nameOf(pc));
}
static void actKill(void *pc) {
    void *lp = localPlayer();
    if (!lp || !pc || !G.pc_RpcMurder) return say("kill unavailable");
    icall<void, void *, bool>(G.pc_RpcMurder, lp, pc, true);
    say("killed " + nameOf(pc));
}
static void actKillWhere(bool (*pred)(void *)) {
    int n = 0;
    void *lp = localPlayer();
    for (void *p : players())
        if (p != lp && !isDead(p) && !isDisc(p) && pred(p)) { actKill(p); n++; }
    say("killed " + std::to_string(n));
}
static void actCompleteTasks(void *pc) {
    if (!pc || !G.pc_RpcCompleteTask || !G.task_get_Id) return say("tasks unavailable");
    auto tl = fp<void *>(pc, G.PC, "myTasks");
    void *l = tl ? *tl : nullptr;
    int n = 0;
    for (int i = 0; i < listSize(l); i++) {
        void *t = listAt(l, i);
        if (!t) continue;
        uint32_t id = icall<uint32_t>(G.task_get_Id, t);
        icall<void, uint32_t>(G.pc_RpcCompleteTask, pc, id);
        n++;
    }
    say("completed " + std::to_string(n) + " tasks");
}
static void actEndGame(int reason) {
    void *gm = G.gm_get_Instance ? scall<void *>(G.gm_get_Instance) : (G.GM ? singleton(G.GM) : nullptr);
    if (!gm || !G.gm_RpcEndGame) return say("GameManager missing");
    icall<void, int, bool>(G.gm_RpcEndGame, gm, reason, false);
    say("end game sent");
}
static void actSabotage(uint8_t sys, uint8_t amount, const char *what) {
    void *ship = G.Ship ? sget(G.Ship, "Instance") : nullptr;
    if (!ship || !G.ship_RpcUpdate) return say("not in a match");
    icall<void, uint8_t, uint8_t>(G.ship_RpcUpdate, ship, sys, amount);
    say(std::string("sabotage: ") + what);
}
static void actReport(void *pc) {
    void *lp = localPlayer();
    if (!lp || !G.pc_CmdReport) return say("report unavailable");
    icall<void, void *>(G.pc_CmdReport, lp, pc ? dataOf(pc) : nullptr);
    say(pc ? "reported body of " + nameOf(pc) : "meeting called");
}
static void actTeleport(void *to) {
    void *lp = localPlayer();
    if (!lp || !to || !G.pc_GetTruePosition || !G.cnt_RpcSnapTo) return say("teleport unavailable");
    V2 pos = icall<V2>(G.pc_GetTruePosition, to);
    auto nt = fp<void *>(lp, G.PC, "NetTransform");
    if (!nt || !*nt) return;
    icall<void, V2>(G.cnt_RpcSnapTo, *nt, pos);
    say("teleported to " + nameOf(to));
}
static void actShift(void *to) {
    void *lp = localPlayer();
    if (!lp || !to || !G.pc_RpcShapeshift) return say("shapeshift unavailable");
    icall<void, void *, bool>(G.pc_RpcShapeshift, lp, to, true);
    say("shapeshift -> " + nameOf(to));
}
static void actRename(const std::string &s) {
    void *lp = localPlayer();
    if (!lp || !G.pc_RpcSetName) return;
    icall<void, void *>(G.pc_RpcSetName, lp, il2cpp_string_new(s.c_str()));
    say("renamed");
}
static void actChat(const std::string &s) {
    void *lp = localPlayer();
    if (!lp || !G.pc_RpcSendChat) return;
    icall<bool, void *>(G.pc_RpcSendChat, lp, il2cpp_string_new(s.c_str()));
    say("chat sent");
}
static void actColor(int c) {
    void *lp = localPlayer();
    if (!lp || !G.pc_RpcSetColor) return;
    icall<void, uint8_t>(G.pc_RpcSetColor, lp, (uint8_t)c);
    say("color " + std::to_string(c));
}

static void actStr(void *m, const std::string &s, const char *what) {
    void *lp = localPlayer();
    if (!lp || !m) return say(std::string(what) + " unavailable");
    icall<void, void *>(m, lp, il2cpp_string_new(s.c_str()));
    say(std::string(what) + " set");
}
static void actLevel(const std::string &s) {
    void *lp = localPlayer();
    if (!lp || !G.pc_RpcSetLevel) return say("level unavailable");
    icall<void, uint32_t>(G.pc_RpcSetLevel, lp, (uint32_t)(atoi(s.c_str()) > 0 ? atoi(s.c_str()) - 1 : 0));
    say("level " + s);
}
static void actKick(void *pc, bool ban) {
    void *auc = G.AUC ? sget(G.AUC, "Instance") : nullptr;
    auto oid = fp<int>(pc, G.PC, "OwnerId");
    if (!auc || !oid || !G.auc_Kick) return say("kick unavailable (host only)");
    icall<void, int, bool>(G.auc_Kick, auc, *oid, ban);
    say(std::string(ban ? "banned " : "kicked ") + nameOf(pc));
}
static void actProtect(void *pc) {
    void *lp = localPlayer();
    if (!lp || !pc || !G.pc_RpcProtect) return say("protect unavailable");
    icall<void, void *, uint8_t>(G.pc_RpcProtect, lp, pc, 0);
    say("protected " + nameOf(pc));
}
// ---------------------------------------------------------------- per-frame
static void setNameText(void *pc, const std::string &txt) {
    auto cos = fp<void *>(pc, G.PC, "cosmetics");
    if (!cos || !*cos || !G.tmp_set_text) return;
    void *k = *(void **)*cos;
    auto nt = fp<void *>(*cos, k, "nameText");
    if (!nt || !*nt) return;
    icall<void, void *>(G.tmp_set_text, *nt, il2cpp_string_new(txt.c_str()));
}

void am_tick() {
    if (!G.ready && !tryInit()) return;
    void *lp = localPlayer();
    if (!lp) { say("ready - waiting for a lobby"); return; }
    say(g_status == "starting..." || g_status.rfind("ready", 0) == 0 || g_status.rfind("waiting", 0) == 0 ? "in game" : g_status);

    // ---- toggles that must be restored when switched off (edge-detected)
    static bool pNoclip, pZoom, pBig, pFull, pSpeed;
    static float pScale = 0;
    static int spamTick = 0;
    static float origSpeed = -1, origGhost = -1, origMax = -1, origMin = -1;
    auto phys = fp<void *>(lp, G.PC, "MyPhysics");
    void *ph = (phys && *phys) ? *phys : nullptr;
    if (ph && fieldIs(G.Phys, "Speed", "System.Single")) {
        auto sp = fp<float>(ph, G.Phys, "Speed");
        auto gs = fp<float>(ph, G.Phys, "GhostSpeed");
        if (fSpeed) {
            if (!pSpeed && sp) { origSpeed = *sp; origGhost = gs ? *gs : -1; }
            if (sp) *sp = g_speed;
            if (gs) *gs = g_speed;
        } else if (pSpeed) {
            if (sp && origSpeed > 0) *sp = origSpeed;
            if (gs && origGhost > 0) *gs = origGhost;
        }
    }
    pSpeed = fSpeed;

    if (G.beh_set_enabled && (fNoclip || pNoclip)) {
        auto col = fp<void *>(lp, G.PC, "Collider");
        if (col && *col) icall<void, bool>(G.beh_set_enabled, *col, !fNoclip);
    }
    pNoclip = fNoclip;

    if (G.pc_ScalePlayer && (fBigMe != pBig || (fBigMe && g_scale != pScale)))
        icall<void, float, float>(G.pc_ScalePlayer, lp, fBigMe ? g_scale : 1.0f, 0.0f);
    pBig = fBigMe;
    pScale = g_scale;
    if (fSpamMeet && ++spamTick % 40 == 0 && G.pc_CmdReport) icall<void, void *>(G.pc_CmdReport, lp, nullptr);

    {
        void *ship = G.Ship ? sget(G.Ship, "Instance") : nullptr;
        if (ship && fieldIs(G.Ship, "MaxLightRadius", "System.Single")) {
            auto mx = fp<float>(ship, G.Ship, "MaxLightRadius");
            auto mn = fp<float>(ship, G.Ship, "MinLightRadius");
            if (fFullbright) {
                if (!pFull && mx && mn) { origMax = *mx; origMin = *mn; }
                if (mx) *mx = 50.0f;
                if (mn) *mn = 50.0f;
            } else if (pFull) {
                if (mx && origMax > 0) *mx = origMax;
                if (mn && origMin > 0) *mn = origMin;
            }
        }
        pFull = fFullbright;
    }

    if ((fZoom || pZoom) && G.cam_get_main && G.cam_set_ortho) {
        void *cam = scall<void *>(G.cam_get_main);
        if (cam) icall<void, float>(G.cam_set_ortho, cam, fZoom ? g_zoom : 3.0f);
    }
    pZoom = fZoom;

    if (fChat && G.HUD && G.chat_SetVisible) {
        void *hud = singleton(G.HUD);
        if (hud) {
            auto ch = fp<void *>(hud, G.HUD, "Chat");
            if (ch && *ch) icall<void, bool>(G.chat_SetVisible, *ch, true);
        }
    }
    if (fNoCd) {
        if (G.pc_SetKillTimer) icall<void, float>(G.pc_SetKillTimer, lp, 0.0f);
        void *r = roleObj(lp);
        setFloat(r, "cooldownSecondsRemaining", 0.0f);
        setFloat(r, "inVentTimeRemaining", 1.0e9f);
        setFloat(lp, "killTimer", 0.0f);
    }
    if (fNoEmerg) {
        auto e = fp<int>(lp, G.PC, "RemainingEmergencies");
        if (e && fieldIs(G.PC, "RemainingEmergencies", "System.Int32")) *e = 99;
    }
    if (fVent || fKillAny) {
        void *r = roleObj(lp);
        if (fVent) setBool(r, "CanVent", true);
        if (fKillAny) setBool(r, "CanUseKillButton", true);
    }
    if (fGhostChat && !hAddChat.on) { if (!installGhostChat()) fGhostChat = false; }
    if (fVotes && G.Meeting && G.PVA && G.tmp_set_text) {
        void *mh = sget(G.Meeting, "Instance");
        auto ps = fp<void *>(mh, G.Meeting, "playerStates");
        void *arr = (ps && *ps) ? *ps : nullptr;
        int n = arr ? *(int *)((char *)arr + 0x18) : 0;
        for (int i = 0; i < n; i++) {
            void *a = *(void **)((char *)arr + 0x20 + 8 * i);
            if (!a) continue;
            auto pid = fp<uint8_t>(a, G.PVA, "<PlayerId>k__BackingField");
            auto vf = fp<uint8_t>(a, G.PVA, "<VotedForId>k__BackingField");
            auto dv = fp<bool>(a, G.PVA, "<DidVote>k__BackingField");
            auto nt = fp<void *>(a, G.PVA, "NameText");
            if (!pid || !vf || !dv || !nt || !*nt || !*dv) continue;
            std::string who = nameOf(playerById(*pid)), to;
            if (*vf == 253) to = "skip";
            else if (*vf < 100) to = nameOf(playerById(*vf));
            else continue;
            icall<void, void *>(G.tmp_set_text, *nt, il2cpp_string_new((who + "\n<size=60%>-> " + to + "</size>").c_str()));
        }
    }
    if (fGhosts && G.pc_set_Visible)
        for (void *p : players()) if (p != lp && isDead(p)) icall<void, bool>(G.pc_set_Visible, p, true);
    if (fRoles)
        for (void *p : players()) {
            uint16_t id = roleOf(p);
            auto r = roleDef(id);
            std::string nm = nameOf(p);
            std::string col = (r && r->imp) ? "#FF1919" : (id == 0 ? "#FFFFFF" : "#8CFFFF");
            setNameText(p, nm + "\n<size=70%><color=" + col + ">" + (r ? r->name : "?") + "</color></size>");
        }
}

// ---------------------------------------------------------------- menu registry
static std::vector<Item> g_items;
std::vector<Item> &am_items() { return g_items; }
const std::string &am_status() { return g_status; }

static Item tog(const char *cat, const char *name, bool *f) {
    Item i; i.cat = cat; i.name = name; i.kind = K_TOGGLE; i.flag = f; return i;
}
static Item action(const char *cat, const char *name, std::function<void()> fn) {
    Item i; i.cat = cat; i.name = name; i.kind = K_ACTION; i.act = fn; return i;
}

void am_init() {
    auto &v = g_items;
    v.clear();

    // --- Roles
    {
        Item p; p.cat = "Roles"; p.name = "Role"; p.kind = K_PICK; p.sel = selRole;
        for (auto &r : ROLES) p.opts.push_back(r.name);
        p.sel = 5;
        p.onPick = [](int i) { selRole = i; };
        v.push_back(p);
    }
    v.push_back(action("Roles", "Set MY role", [] { actSetRole(localPlayer(), ROLES[selRole].id); }));
    v.push_back(action("Roles", "Set TARGET's role", [] { actSetRole(targetPC(), ROLES[selRole].id); }));
    v.push_back(action("Roles", "Make everyone this role", [] {
        for (void *p : players()) actSetRole(p, ROLES[selRole].id);
    }));
    v.push_back(tog("Roles", "Show roles above heads", &fRoles));
    v.push_back(tog("Roles", "Unlock vents (any role)", &fVent));
    v.push_back(tog("Roles", "Kill button for any role", &fKillAny));
    v.push_back(action("Roles", "Revive me", [] {
        if (void *lp = localPlayer()) if (G.pc_Revive) icall<void>(G.pc_Revive, lp);
    }));

    // --- Target (shared by several tabs)
    {
        Item p; p.cat = "Players"; p.name = "Target"; p.kind = K_PICK;
        p.refresh = [] {
            auto &it = g_items;
            for (auto &x : it) if (x.name == "Target") {
                x.opts.clear(); targetIds.clear();
                for (void *pc : players()) {
                    x.opts.push_back(nameOf(pc) + (isDead(pc) ? " (dead)" : ""));
                    targetIds.push_back(playerId(pc));
                }
                if (x.opts.empty()) { x.opts.push_back("(no players)"); targetIds.push_back(-1); }
                if (x.sel >= (int)x.opts.size()) x.sel = 0;
                g_targetId = targetIds[x.sel];
            }
        };
        p.onPick = [](int i) { if (i >= 0 && i < (int)targetIds.size()) g_targetId = targetIds[i]; };
        p.opts.push_back("(tap to load)");
        v.push_back(p);
    }
    v.push_back(action("Players", "Kill target", [] { actKill(targetPC()); }));
    v.push_back(action("Players", "Teleport to target", [] { actTeleport(targetPC()); }));
    v.push_back(action("Players", "Shapeshift into target", [] { actShift(targetPC()); }));
    v.push_back(action("Players", "Report target's body (fake)", [] { actReport(targetPC()); }));
    v.push_back(action("Players", "Protect target", [] { actProtect(targetPC()); }));
    v.push_back(action("Players", "Kick target (host)", [] { actKick(targetPC(), false); }));
    v.push_back(action("Players", "Ban target (host)", [] { actKick(targetPC(), true); }));
    v.push_back(action("Players", "Kill everyone", [] { actKillWhere([](void *) { return true; }); }));
    v.push_back(action("Players", "Kill all impostors", [] { actKillWhere([](void *p) { return isImpRole(roleOf(p)); }); }));
    v.push_back(action("Players", "Kill all crewmates", [] { actKillWhere([](void *p) { return !isImpRole(roleOf(p)); }); }));

    // --- Game
    v.push_back(action("Game", "Call meeting", [] { actReport(nullptr); }));
    v.push_back(action("Game", "Close meeting", [] {
        void *m = G.Meeting ? sget(G.Meeting, "Instance") : nullptr;
        if (m && G.meet_RpcClose) { icall<void>(G.meet_RpcClose, m); say("meeting closed"); } else say("no meeting");
    }));
    v.push_back(action("Game", "Finish MY tasks", [] { actCompleteTasks(localPlayer()); }));
    v.push_back(action("Game", "Finish ALL tasks (everyone)", [] { for (void *p : players()) actCompleteTasks(p); }));
    v.push_back(action("Game", "Force CREWMATES win", [] { actEndGame(1); }));
    v.push_back(action("Game", "Force IMPOSTORS win", [] { actEndGame(3); }));
    v.push_back(action("Game", "Sabotage: reactor", [] { actSabotage(3, 128, "reactor"); }));
    v.push_back(action("Game", "Sabotage: oxygen", [] { actSabotage(8, 128, "oxygen"); }));
    v.push_back(action("Game", "Sabotage: comms", [] { actSabotage(14, 128, "comms"); }));
    v.push_back(action("Game", "Sabotage: lights", [] { actSabotage(7, 128 | 4, "lights"); }));
    v.push_back(tog("Game", "Spam meetings", &fSpamMeet));
    v.push_back(action("Game", "Close all doors", [] {
        void *s = G.Ship ? sget(G.Ship, "Instance") : nullptr;
        if (!s || !G.ship_CloseDoors) return say("no doors / not in a match");
        for (int t = 0; t < 40; t++) icall<void, uint8_t>(G.ship_CloseDoors, s, (uint8_t)t);
        say("doors closed");
    }));
    v.push_back(action("Game", "Repair sabotages", [] {
        void *s = G.Ship ? sget(G.Ship, "Instance") : nullptr;
        if (s && G.ship_Repair) { icall<void>(G.ship_Repair, s); say("repaired"); }
    }));

    // --- Cheats / client
    v.push_back(tog("Client", "See ghosts", &fGhosts));
    v.push_back(tog("Client", "Read ghost chat (needs JIT)", &fGhostChat));
    v.push_back(tog("Client", "Reveal votes in meetings", &fVotes));
    v.push_back(tog("Client", "Unlock chat anytime", &fChat));
    v.push_back(tog("Client", "Fullbright (no dark)", &fFullbright));
    v.push_back(tog("Client", "Zoom out", &fZoom));
    v.push_back(tog("Client", "Noclip", &fNoclip));
    v.push_back(tog("Client", "Speed boost", &fSpeed));
    {
        Item p; p.cat = "Client"; p.name = "Speed"; p.kind = K_PICK;
        static const float V[] = {2.5f, 4, 6, 10, 20};
        for (float f : V) p.opts.push_back(std::to_string((int)f) + "x");
        p.opts[0] = "2.5x"; p.sel = 1; g_speed = 4;
        p.onPick = [](int i) { g_speed = V[i % 5]; };
        v.push_back(p);
        Item z; z.cat = "Client"; z.name = "Zoom level"; z.kind = K_PICK;
        static const float Z[] = {6, 9, 14, 20};
        for (float f : Z) z.opts.push_back(std::to_string((int)f));
        z.sel = 1;
        z.onPick = [](int i) { g_zoom = Z[i % 4]; };
        v.push_back(z);
        Item r; r.cat = "Client"; r.name = "Size"; r.kind = K_PICK;
        static const float S[] = {0.5f, 1.5f, 2, 3, 5};
        for (float f : S) r.opts.push_back(std::to_string(f).substr(0, 3) + "x");
        r.sel = 2;
        r.onPick = [](int i) { g_scale = S[i % 5]; };
        v.push_back(r);
    }
    v.push_back(tog("Client", "Resize me (2x)", &fBigMe));
    v.push_back(tog("Client", "No cooldowns (kill/abilities)", &fNoCd));
    v.push_back(tog("Client", "Unlimited emergency meetings", &fNoEmerg));

    // --- Me
    {
        Item c; c.cat = "Me"; c.name = "Color"; c.kind = K_PICK;
        for (int i = 0; i < 18; i++) c.opts.push_back("Color " + std::to_string(i));
        c.onPick = [](int i) { selColor = i; };
        v.push_back(c);
    }
    v.push_back(action("Me", "Apply color", [] { actColor(selColor); }));
    {
        Item t; t.cat = "Me"; t.name = "Rename me..."; t.kind = K_TEXT; t.actText = actRename; v.push_back(t);
        Item c; c.cat = "Me"; c.name = "Send chat message..."; c.kind = K_TEXT; c.actText = actChat; v.push_back(c);
        auto txt = [&](const char *n, std::function<void(const std::string &)> f) {
            Item i; i.cat = "Me"; i.name = n; i.kind = K_TEXT; i.actText = f; v.push_back(i);
        };
        txt("Set hat id... (e.g. hat_astronaut)", [](const std::string &x) { actStr(G.pc_RpcSetHat, x, "hat"); });
        txt("Set visor id...", [](const std::string &x) { actStr(G.pc_RpcSetVisor, x, "visor"); });
        txt("Set skin id...", [](const std::string &x) { actStr(G.pc_RpcSetSkin, x, "skin"); });
        txt("Set pet id...", [](const std::string &x) { actStr(G.pc_RpcSetPet, x, "pet"); });
        txt("Set nameplate id...", [](const std::string &x) { actStr(G.pc_RpcSetNamePlate, x, "nameplate"); });
        txt("Spoof level...", actLevel);
    }
}
