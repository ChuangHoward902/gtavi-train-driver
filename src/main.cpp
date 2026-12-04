// train_driver - SHVI plugin (EXPERIMENTAL, story mode only)
//
// Drive the trains. J (train_driver.ini [train] key) puts you in the driver's
// seat of the nearest train, wherever it is on the map; J again gets you out.
// In the train: W faster, S slower and then backwards, Space brakes, H whistles.
// The speed eases toward what you ask, so a long train doesn't jump.
//
// The game has no native that makes a train here by name, so the plugin takes
// one that is already running (ambient trains are switched on at start).
// Trains are found by model (the vehicle catalogue's train models) and by
// IS_THIS_MODEL_A_TRAIN.
//
// train_driver.ini next to the plugin, [train]:
//   key=J              board / leave (a letter, or a virtual-key number)
//   max_kmh=120        top speed forward
//   reverse_kmh=30     top speed backwards
//   accel=2.5          km/h per 0.1 s while W or S is held
//   brake=8            km/h per 0.1 s while Space is held
//   stations=0         1 = the train still stops at stations on its own
//   hud=1              speed at the bottom of the screen
// Read again every few seconds. Everything goes to shvi\shvi.log ("train_driver:").

#include <shvi/natives_full.hpp>
#include <shvi/shvi.hpp>
#include <shvi/vi_ui.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

namespace {

namespace N = shvi::nativedb::all;
using shvi::nativedb::Vec3;
using Ref = shvi_entity_ref;

void Log(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    shvi::api()->log(b);
}

std::wstring IniPath() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&IniPath), &self);
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(self, p, MAX_PATH);
    std::wstring s = p;
    return s.substr(0, s.find_last_of(L'.')) + L".ini";
}

float IniFloat(const std::wstring& ini, const wchar_t* key, float def) {
    wchar_t d[32], v[64];
    std::swprintf(d, 32, L"%g", def);
    GetPrivateProfileStringW(L"train", key, d, v, 64, ini.c_str());
    return static_cast<float>(_wtof(v));
}

struct Settings {
    int key = 'J';
    float maxKmh = 120, reverseKmh = 30, accel = 2.5f, brake = 8, reach = 60;
    bool stations = false, hud = true;
};

Settings Load(const std::wstring& ini) {
    Settings s;
    wchar_t k[16] = {};
    GetPrivateProfileStringW(L"train", L"key", L"J", k, 16, ini.c_str());
    if (k[0] && !k[1]) s.key = std::towupper(k[0]);
    else if (int n = _wtoi(k); n > 0 && n < 256) s.key = n;
    s.maxKmh = std::clamp(IniFloat(ini, L"max_kmh", s.maxKmh), 10.0f, 400.0f);
    s.reverseKmh = std::clamp(IniFloat(ini, L"reverse_kmh", s.reverseKmh), 0.0f, 100.0f);
    s.accel = std::clamp(IniFloat(ini, L"accel", s.accel), 0.1f, 50.0f);
    s.brake = std::clamp(IniFloat(ini, L"brake", s.brake), 0.1f, 100.0f);
    s.reach = std::clamp(IniFloat(ini, L"reach", s.reach), 5.0f, 150.0f);
    s.stations = GetPrivateProfileIntW(L"train", L"stations", 0, ini.c_str()) != 0;
    s.hud = GetPrivateProfileIntW(L"train", L"hud", 1, ini.c_str()) != 0;
    return s;
}

// Keys only count while the game is in front.
bool GameInFront() {
    HWND w = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return true;
    bool game = false;
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t name[MAX_PATH];
        DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, name, &n)) {
            const wchar_t* base = std::wcsrchr(name, static_cast<wchar_t>(92));
            game = _wcsicmp(base ? base + 1 : name, L"victory.exe") == 0;
        }
        CloseHandle(h);
    }
    return game;
}
bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool Valid(const Ref& r) { return r.lo || r.hi; }
bool Same(const Ref& a, const Ref& b) { return a.lo == b.lo && a.hi == b.hi; }

std::uint64_t ModelOf(const Ref& r) {
    return shvi::invoke<std::uint64_t>(shvi::sdk::EngineHash("GET_ENTITY_MODEL"), r.lo, r.hi);
}

// Engines first: the front car is the one to drive. From the trainer's
// vehicle catalogue (64-bit model keys).
struct TrainModel { std::uint64_t key; const char* name; bool engine; };
constexpr TrainModel kTrains[] = {
    {0x9C1EF98E53D915CFull, "freight", true},
    {0xB93E52D4DD9036FFull, "train", true},
    {0x64784D26585B4C19ull, "freightgrain", false},
    {0x1D8B67FC5923E749ull, "freighttrailer", false},
    {0x2B33B0680B745963ull, "traincar2", false},
};

const TrainModel* KnownTrain(std::uint64_t model) {
    for (const auto& t : kTrains)
        if (t.key == model) return &t;
    return nullptr;
}

// Metro cars: no seats, so they are left alone.
constexpr std::uint64_t kMetro[] = {0x0D9CA116D9C1B64Aull, 0xFC6D3606FCE5C4B4ull};

bool IsTrain(const Ref& v, const char** name, bool* engine) {
    const std::uint64_t m = ModelOf(v);
    for (std::uint64_t k : kMetro)
        if (k == m) return false;
    if (const TrainModel* t = KnownTrain(m)) {
        *name = t->name;
        *engine = t->engine;
        return true;
    }
    // Other train models: ask the game (it takes the model key in one cell).
    static int asked = 0;
    const bool yes = shvi::invoke<bool>(shvi::sdk::EngineHash("IS_THIS_MODEL_A_TRAIN"), m);
    if (yes && asked < 5) {
        ++asked;
        Log("train_driver: model %016llX is a train by IS_THIS_MODEL_A_TRAIN", static_cast<unsigned long long>(m));
    }
    *name = "train";
    *engine = true;
    return yes;
}

float Dist(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The nearest train: its engine when one is found, else any car of it.
Ref NearestTrain(const Ref& me, float* outDist, const char** outName) {
    static std::vector<Ref> all(2048);
    const int n = std::clamp(shvi::world_get_all(SHVI_ENTITY_VEHICLE, all.data(), static_cast<int>(all.size())), 0,
                             static_cast<int>(all.size()));
    const Vec3 my = N::GET_ENTITY_COORDS(me, true);
    Ref best{};
    float bestD = 1e9f;
    bool bestEngine = false;
    const char* bestName = "";
    int trains = 0;
    for (int i = 0; i < n; ++i) {
        const Ref& v = all[i];
        if (!Valid(v)) continue;
        const char* name;
        bool engine;
        if (!IsTrain(v, &name, &engine)) continue;
        ++trains;
        const float d = Dist(my, N::GET_ENTITY_COORDS(v, true));
        // An engine wins over a closer carriage within 150 m of it.
        const bool better = (engine && !bestEngine && d < bestD + 150) || (engine == bestEngine && d < bestD) ||
                            (!Valid(best));
        if (better) { best = v; bestD = d; bestEngine = engine; bestName = name; }
    }
    static int lastTrains = -1;
    if (trains != lastTrains) {
        lastTrains = trains;
        Log("train_driver: %d train car(s) in the world (%d vehicles)", trains, n);
    }
    *outDist = bestD;
    *outName = bestName;
    return best;
}

void Text(const char* s, float x, float y, float scale, std::uint32_t rgba) {
    shvi::invoke<void>(shvi::vi::engine::UI_DRAW_TEXT, s, x, y, scale, 0, rgba, 1);
}
void Rect(float x, float y, float w, float h, std::uint32_t rgba) {
    shvi::invoke<void>(shvi::vi::engine::UI_DRAW_RECT, x, y, w, h, rgba);
}

void ScriptMain(void*) {
    const std::wstring ini = IniPath();
    Settings s = Load(ini);
    N::SET_RANDOM_TRAINS(true);
    Log("train_driver: ready. %c boards the nearest train / gets out; W S speed, Space brake, H whistle",
        s.key < 128 ? static_cast<char>(s.key) : '?');

    Ref train{};
    // Boarding: first you are put beside the train (a far train is only a
    // stand-in with no seats until you are near), then into a seat: the
    // driver's, else any free one. Speed control starts once you sit.
    enum class Mode { None, Approach, Boarding, Seated } mode = Mode::None;
    int boardFrames = 0;
    float kmh = 0;          // asked speed, + forward
    bool keyWas = false, hornWas = false;
    std::uint64_t lastTick = GetTickCount64();
    ULONGLONG msgUntil = 0;
    char msg[96] = {};

    auto seated = [&](const Ref& me) { return Same(N::GET_PED_IN_VEHICLE_SEAT(train, -1), me); };
    auto stop = [&](const char* why) {
        Log("train_driver: %s", why);
        train = {};
        mode = Mode::None;
        kmh = 0;
    };

    for (unsigned frame = 1;; ++frame) {
        if (frame % 300 == 0) s = Load(ini);
        const std::uint64_t now = GetTickCount64();
        const float dt = std::clamp(static_cast<float>(now - lastTick) / 1000.0f, 0.0f, 0.1f);
        lastTick = now;

        const Ref me = N::PLAYER_PED_ID();
        const bool front = GameInFront();
        const bool key = front && Down(s.key);

        if (Valid(train) && N::IS_ENTITY_DEAD(me)) stop("you died; out of the train");
        auto inTrain = [&] { return Same(N::GET_VEHICLE_PED_IS_USING(me, false), train); };
        if (mode == Mode::Seated && !inTrain()) stop("out of the train");
        if (Valid(train) && !N::DOES_ENTITY_EXIST(train)) stop("the train is gone");

        if (mode == Mode::Approach) {
            // Stay beside it while it streams in.
            ++boardFrames;
            if (boardFrames >= 30) {
                const int seatsN = N::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(train);
                if (seatsN < 0) {
                    Log("train_driver: model %016llX has no seats; skipped",
                        static_cast<unsigned long long>(ModelOf(train)));
                    std::snprintf(msg, sizeof(msg), "This train has no seats");
                    msgUntil = now + 3000;
                    train = {};
                    mode = Mode::None;
                }
            }
            if (mode == Mode::Approach && boardFrames >= 30) {
                const Ref driver = N::GET_PED_IN_VEHICLE_SEAT(train, -1);
                if (Valid(driver) && !Same(driver, me)) {
                    N::SET_ENTITY_AS_MISSION_ENTITY(driver, true, true);
                    N::SET_ENTITY_COORDS(driver, N::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(train, Vec3{-4.0f, 0, 0, 0}),
                                         false, false, false, false, 0);
                    Log("train_driver: moved the train's driver out");
                }
                Log("train_driver: beside the train; seats %d, driver seat free %d",
                    N::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(train),
                    N::IS_VEHICLE_SEAT_FREE(train, -1));
                mode = Mode::Boarding;
                boardFrames = 0;
            }
        } else if (mode == Mode::Boarding) {
            // One seat every 8 frames: driver, then any free seat, then 0-3.
            static const int seats[] = {-1, -1, -2, 0, 1, 2, 3};
            const int step = boardFrames / 8, at = boardFrames % 8;
            ++boardFrames;
            if (inTrain()) {
                mode = Mode::Seated;
                kmh = N::GET_ENTITY_SPEED(train) * 3.6f;
                N::SET_TRAIN_STOPS_FOR_STATIONS(train, s.stations);
                Log("train_driver: in the train (driver %s)", Same(N::GET_PED_IN_VEHICLE_SEAT(train, -1), me) ? "yes" : "no");
                std::snprintf(msg, sizeof(msg), "In the train. W/S speed, Space brake, J out");
                msgUntil = now + 3000;
            } else if (step >= static_cast<int>(std::size(seats))) {
                Log("train_driver: no seat took you; giving up");
                std::snprintf(msg, sizeof(msg), "Couldn't get into this train");
                msgUntil = now + 3000;
                train = {};
                mode = Mode::None;
            } else if (at == 0) {
                if (step == 1) N::TASK_WARP_PED_INTO_VEHICLE(me, train, -1);
                else N::SET_PED_INTO_VEHICLE(me, train, seats[step]);
                Log("train_driver: trying seat %d%s", seats[step], step == 1 ? " (task)" : "");
            }
        }

        if (key && !keyWas) {
            if (Valid(train)) {
                // Out: stop it and step off beside it.
                N::SET_TRAIN_CRUISE_SPEED(train, 0.0f);
                if (mode == Mode::Seated) N::TASK_LEAVE_VEHICLE(me, train, 16, Ref{}, 0, 0);
                Log("train_driver: leaving the train at %.0f km/h", kmh);
                stop("left");
            } else {
                float d;
                const char* name;
                const Ref t = NearestTrain(me, &d, &name);
                if (!Valid(t)) {
                    std::snprintf(msg, sizeof(msg), "No train nearby. Try near the tracks.");
                    Log("train_driver: no train in the world");
                } else if (d > s.reach) {
                    // A far jump next to a moving train hung the game: walk closer.
                    std::snprintf(msg, sizeof(msg), "Nearest train is %.0f m away. Get within %.0f m.", d, s.reach);
                    Log("train_driver: nearest train %.0f m away, over reach %.0f", d, s.reach);
                } else {
                    train = t;
                    mode = Mode::Approach;
                    boardFrames = 0;
                    N::SET_ENTITY_COORDS(me, N::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(t, Vec3{3.0f, 0, 1.0f, 0}), false,
                                         false, false, false, 0);
                    std::snprintf(msg, sizeof(msg), "Going to the %s (%.0f m away)...", name, d);
                    Log("train_driver: going to the %s %.0f m away, model %016llX", name, d,
                        static_cast<unsigned long long>(ModelOf(t)));
                }
                msgUntil = now + 3000;
            }
        }
        keyWas = key;

        if (mode == Mode::Seated) {
            if (front && Down('W')) kmh += s.accel * 10 * dt;
            if (front && Down('S')) kmh -= s.accel * 10 * dt;
            if (front && Down(VK_SPACE)) {
                const float step = s.brake * 10 * dt;
                kmh = std::fabs(kmh) <= step ? 0 : kmh - std::copysign(step, kmh);
            }
            kmh = std::clamp(kmh, -s.reverseKmh, s.maxKmh);
            const float ms = kmh / 3.6f;
            N::SET_TRAIN_CRUISE_SPEED(train, ms);
            N::SET_TRAIN_SPEED(train, ms);

            const bool horn = front && Down('H');
            if (horn && !hornWas) N::_TRIGGER_TRAIN_WHISTLE(train, 0, false, false);
            hornWas = horn;

            if (s.hud) {
                char b[64];
                const float real = N::GET_ENTITY_SPEED(train) * 3.6f;
                std::snprintf(b, sizeof(b), "%s %3.0f km/h", kmh < -0.5f ? "R" : "D", std::fabs(real));
                Rect(0.5f, 0.925f, 0.14f, 0.05f, 0x000000A0);
                Text(b, 0.5f, 0.905f, 0.5f, 0xFFFFFFFF);
                Text("W/S speed  Space brake  H whistle  J out", 0.5f, 0.955f, 0.22f, 0xFFFFFFB0);
            }
        }
        if (now < msgUntil && msg[0]) Text(msg, 0.5f, 0.85f, 0.35f, 0xFFE070FF);

        shvi::wait(0);
    }
}

}  // namespace

extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if (!api || api->abi_major != SHVI_ABI_MAJOR || !SHVI_API_HAS(api, world_get_all)) return SHVI_E_ABI_MISMATCH;
    shvi::api() = api;
    return api->script_register(SHVI_THIS_MODULE, &ScriptMain, nullptr);
}
