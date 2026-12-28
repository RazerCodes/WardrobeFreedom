#include "WardrobeShowerCamera.h"
#include "WardrobeOutfitAction.h"
#include "WardrobePad.h"

#include <windows.h>
#include <vise/game_ui.hpp>
#include <vise_game.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace wardrobe {
namespace {

using namespace vise::natives;
using vise::game::NativeInvoker;
using vise::Vec3;

constexpr std::array shower_actions{0xF33EE148u, 0xEBD947BAu, 0xDA6B2BACu, 0x7576AE41u};
constexpr auto camera_kind = vise::game::joaat32("DEFAULT_SCRIPTED_CAMERA");
constexpr auto look_horizontal = vise::game::joaat32("INPUT_LOOK_LR");
constexpr auto look_vertical = vise::game::joaat32("INPUT_LOOK_UD");
constexpr auto zoom_in = vise::game::joaat32("INPUT_FRONTEND_LEFT");
constexpr auto zoom_out = vise::game::joaat32("INPUT_FRONTEND_RIGHT");
constexpr float min_radius = 0.45f;
constexpr float near_clip = 0.045f;
constexpr float wall_gap = 0.05f;
constexpr float max_radius = 2.4f;
constexpr float turn = 2.0f * std::numbers::pi_v<float>;

vise_gameui_api_v1 game_ui{};
struct Orbit {
    int32_t camera{-1};
    vise::NativeHandle actor;
    Vec3 last_pivot;
    float yaw{};
    float pitch{};
    float radius{};
    float pivot_height{};
    float yaw_offset{};
    float roll{};
    bool moved{};
    ULONGLONG started{};
    float stock_near{};
};
Orbit orbit;

// Store the actual rendered pose as well as the requested orbit. The wall
// check may have pulled the camera closer than the player's selected radius.
struct GroomingView {
    bool active{};
    float yaw{}, pitch{}, radius{};
    bool moved{};
    Vec3 position{}, rotation{};
    float height{};
};
GroomingView view;
ULONGLONG confirmed_at{};
ULONGLONG retry_after{};
bool release_on_next_tick{};
HHOOK mouse_hook{};
std::atomic<int> mouse_x{}, mouse_y{}, wheel_delta{};
ULONGLONG last_mouse_move{};

bool finite(Vec3 vector) {
    return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
}

bool bind_prompt_stack() {
    if (game_ui.prompt_stack_snapshot)
        return true;
    const auto core = GetModuleHandleW(L"vise_core.dll");
    if (!core)
        return false;
    using GetApi = int (VISE_CALL*)(void*, uint32_t);
    const auto get_api = reinterpret_cast<GetApi>(GetProcAddress(core, "vise_core_get_gameui_api"));
    vise_gameui_api_v1 candidate{};
    if (!get_api || !get_api(&candidate, sizeof(candidate)) ||
        candidate.version != VISE_GAMEUI_API_VERSION ||
        candidate.size < offsetof(vise_gameui_api_v1, prompt_stack_snapshot) +
                             sizeof(candidate.prompt_stack_snapshot) ||
        !candidate.prompt_stack_snapshot)
        return false;
    game_ui = candidate;
    return true;
}

bool shower_prompts(ULONGLONG now) {
    if (!bind_prompt_stack())
        return false;
    vise_gameui_prompt_stack_v1 sample{};
    sample.size = sizeof(sample);
    if (game_ui.prompt_stack_snapshot(game_ui.ctx, 100, &sample) != VISE_OK ||
        sample.count > std::size(sample.hashes))
        return false;

    const auto end = sample.hashes + sample.count;
    const auto contains = [&](uint32_t hash) { return std::find(sample.hashes, end, hash) != end; };
    if (std::all_of(shower_actions.begin(), shower_actions.end(), contains)) {
        confirmed_at = now;
        return true;
    }
    // The VISE snapshot occasionally drops the entire group or individual rows.
    // A nonempty sample with other prompts ends the orbit immediately.
    // Our controls are also visible in the stack. They must neither keep
    // the shower alive on their own nor turn a dropped stock sample into an exit.
    const auto own = [](uint32_t hash) {
        return hash == vise::game::joaat32("INPUT_FRONTEND_LS") ||
               hash == vise::game::joaat32("INPUT_FRONTEND_RS") ||
               hash == zoom_in || hash == zoom_out;
    };
    return orbit.camera >= 0 && now - confirmed_at <= 1600 &&
        (std::all_of(sample.hashes, end, own) ||
         std::any_of(shower_actions.begin(), shower_actions.end(), contains));
}

float input_axis(const NativeInvoker& native, uint32_t action) {
    auto value = native.call<float>(PAD::GET_CONTROL_UNBOUND_NORMAL, int32_t{0}, action);
    if (!std::isfinite(value) || std::abs(value) < 0.0001f)
        value = native.call<float>(PAD::GET_CONTROL_NORMAL, int32_t{0}, action);
    return std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
}

int controller_zoom() {
    // The stock interaction suppresses frontend D-pad actions.
    const auto buttons = pad_buttons();
    return int(pad_down(buttons, pad_right)) - int(pad_down(buttons, pad_left));
}

LRESULT CALLBACK observe_mouse(int code, WPARAM operation, LPARAM data) {
    if (code >= 0 && operation == PM_REMOVE) {
        const auto& message = *reinterpret_cast<const MSG*>(data);
        if (message.message == WM_INPUT) {
            RAWINPUT input{};
            UINT size = sizeof(input);
            const auto copied = GetRawInputData(reinterpret_cast<HRAWINPUT>(message.lParam),
                                                RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER));
            if (copied != UINT_MAX && copied >= offsetof(RAWINPUT, data.mouse) + sizeof(RAWMOUSE) &&
                input.header.dwType == RIM_TYPEMOUSE) {
                const auto& mouse = input.data.mouse;
                if (!(mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                    mouse_x.fetch_add(mouse.lLastX, std::memory_order_relaxed);
                    mouse_y.fetch_add(mouse.lLastY, std::memory_order_relaxed);
                }
                if (mouse.usButtonFlags & RI_MOUSE_WHEEL)
                    wheel_delta.fetch_add(static_cast<SHORT>(mouse.usButtonData), std::memory_order_relaxed);
            }
        }
    }
    return CallNextHookEx(nullptr, code, operation, data);
}

void discard_mouse() {
    if (mouse_hook) {
        UnhookWindowsHookEx(mouse_hook);
        mouse_hook = nullptr;
    }
    mouse_x.store(0, std::memory_order_relaxed);
    mouse_y.store(0, std::memory_order_relaxed);
    wheel_delta.store(0, std::memory_order_relaxed);
    last_mouse_move = 0;
}

void bind_mouse() {
    if (mouse_hook)
        return;
    // Observe raw mouse messages without changing registrations or consuming input.
    DWORD process{};
    const auto window_thread = GetWindowThreadProcessId(GetForegroundWindow(), &process);
    if (window_thread && process == GetCurrentProcessId())
        mouse_hook = SetWindowsHookExW(WH_GETMESSAGE, observe_mouse, nullptr, window_thread);
}

bool foreground_game() {
    DWORD process{};
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

void end_orbit(vise::Host host, const char* reason = "requested") {
    stop_shower_grooming(host, game_ui);
    view = {};
    if (orbit.camera < 0)
        return;
    discard_mouse();
    const NativeInvoker native(host);
    const auto exists = native.try_call<bool>(CAMERA::DOES_CAM_EXIST, orbit.camera);
    const auto rendering = native.try_call<bool>(CAMERA::IS_CAM_RENDERING, orbit.camera);
    if (!exists || !rendering)
        return;
    if (*rendering && !native.invoke_void(
            CAMERA::RENDER_SCRIPT_CAMS, false, false, int32_t{0}, true, false, int32_t{0}))
        return;
    if (*exists && !native.invoke_void(CAMERA::DESTROY_CAM, orbit.camera, false))
        return;
    orbit = {};
    confirmed_at = 0;
    retry_after = GetTickCount64() + 250;
    char status[96]{};
    std::snprintf(status, sizeof(status), "shower orbit: camera released (%s)", reason);
    host.log(VISE_LOG_INFO, status);
}

bool begin_orbit(vise::Host host, const NativeInvoker& native, vise::NativeHandle actor,
                 Vec3 actor_position, ULONGLONG now) {
    if (!native.call<bool>(CAMERA::IS_GAMEPLAY_CAM_RENDERING))
        return false;
    const auto coord = native.try_call<Vec3>(CAMERA::GET_FINAL_RENDERED_CAM_COORD);
    const auto rot = native.try_call<Vec3>(CAMERA::GET_FINAL_RENDERED_CAM_ROT, int32_t{2});
    const auto fov = native.try_call<float>(CAMERA::GET_FINAL_RENDERED_CAM_FOV);
    const auto stock_near = native.try_call<float>(CAMERA::GET_FINAL_RENDERED_CAM_NEAR_CLIP);
    if (!coord || !rot || !fov || !finite(*coord) || !finite(*rot) || !std::isfinite(*fov))
        return false;

    // The title determines the initial framing. Intersect its viewing pitch
    // with the actor's horizontal position to obtain the orbit height.
    const auto horizontal = std::hypot(coord->x - actor_position.x, coord->y - actor_position.y);
    if (horizontal < 0.15f || std::abs(rot->x) > 1.2f)
        return false;
    const Vec3 pivot{actor_position.x, actor_position.y,
                     coord->z + std::tan(rot->x) * horizontal};
    const Vec3 offset{coord->x - pivot.x, coord->y - pivot.y, coord->z - pivot.z};
    const auto yaw = std::atan2(offset.x, -offset.y);
    const auto pitch = std::atan2(offset.z, horizontal);
    const auto camera = native.call<int32_t>(CAMERA::CREATE_CAMERA_WITH_PARAMS, camera_kind, *coord,
                                              *rot, *fov, false, int32_t{2});
    if (camera < 0 || !native.call<bool>(CAMERA::DOES_CAM_EXIST, camera))
        return false;
    if (!native.invoke_void(CAMERA::SET_CAM_ACTIVE, camera, true) ||
        !native.invoke_void(CAMERA::RENDER_SCRIPT_CAMS, true, false, int32_t{0}, true, false, int32_t{0})) {
        native.invoke_void(CAMERA::DESTROY_CAM, camera, false);
        return false;
    }
    if (stock_near && std::isfinite(*stock_near) && *stock_near > 0.0f)
        native.invoke_void(CAMERA::SET_CAM_NEAR_CLIP, camera, *stock_near);
    orbit = {camera, actor, pivot, yaw, pitch, std::hypot(horizontal, offset.z),
             pivot.z - actor_position.z, std::remainder(rot->z - yaw, turn), rot->y, false, now};
    orbit.stock_near = stock_near.value_or(0.0f);
    char initial[160]{};
    std::snprintf(initial, sizeof(initial),
        "shower orbit: stock pose %.3f %.3f %.3f / %.3f %.3f %.3f, pivot height %.3f",
        coord->x, coord->y, coord->z, rot->x, rot->y, rot->z, orbit.pivot_height);
    host.log(VISE_LOG_INFO, initial);
    bind_mouse();
    host.log(VISE_LOG_INFO, mouse_hook ? "shower orbit: camera acquired with raw mouse"
                                      : "shower orbit: camera acquired");
    return true;
}

void switch_view(const NativeInvoker& native, bool editing) {
    if (editing == view.active)
        return;
    if (editing) {
        const auto coord = native.try_call<Vec3>(CAMERA::GET_CAM_COORD, orbit.camera);
        const auto rot = native.try_call<Vec3>(CAMERA::GET_CAM_ROT, orbit.camera, int32_t{2});
        if (!coord || !rot || !finite(*coord) || !finite(*rot))
            return;
        view = {true, orbit.yaw, orbit.pitch, orbit.radius, orbit.moved, *coord, *rot, orbit.pivot_height};
        return;
    }
    orbit.yaw = view.yaw;
    orbit.pitch = view.pitch;
    orbit.radius = view.radius;
    orbit.moved = view.moved;
    native.invoke_void(CAMERA::SET_CAM_COORD, orbit.camera, view.position, false);
    native.invoke_void(CAMERA::SET_CAM_ROT, orbit.camera, view.rotation, int32_t{2}, false);
    if (!orbit.moved && std::isfinite(orbit.stock_near) && orbit.stock_near > 0.0f)
        native.invoke_void(CAMERA::SET_CAM_NEAR_CLIP, orbit.camera, orbit.stock_near);
    view = {};
}

void update_orbit(const NativeInvoker& native, Vec3 pivot, float seconds, int zoom_direction) {
    if (view.active) {
        // The story ped's origin is at the hips. Keep the current distance,
        // angles and wall checks, and ease only the height of the pivot.
        view.height = std::lerp(view.height, 0.025f, 1.0f - std::exp(-10.0f * seconds));
        pivot.z += view.height - orbit.pivot_height;
    }
    const auto old_yaw = orbit.yaw;
    const auto old_pitch = orbit.pitch;
    const auto old_radius = orbit.radius;
    const auto dx = mouse_x.exchange(0, std::memory_order_relaxed);
    const auto dy = mouse_y.exchange(0, std::memory_order_relaxed);
    const auto wheel = wheel_delta.exchange(0, std::memory_order_relaxed);
    const auto now = GetTickCount64();
    if (dx || dy)
        last_mouse_move = now;
    // Recent raw mouse input takes precedence to avoid applying a translated stick value twice.
    const bool recent_mouse = last_mouse_move && now - last_mouse_move < 55;
    const auto yaw_delta = recent_mouse ? static_cast<float>(std::clamp(dx, -180, 180)) * 0.0035f
                                      : input_axis(native, look_horizontal) * 2.65f * seconds;
    const auto pitch_delta = recent_mouse ? static_cast<float>(std::clamp(dy, -180, 180)) * 0.0030f
                                        : input_axis(native, look_vertical) * 1.6f * seconds;
    const auto radius_delta = static_cast<float>(zoom_direction) * 0.9f * seconds -
                              static_cast<float>(wheel) * (0.12f / WHEEL_DELTA);
    const bool input = std::abs(yaw_delta) > 0.0001f || std::abs(pitch_delta) > 0.0001f ||
                       std::abs(radius_delta) > 0.0001f;
    if (!input && !orbit.moved && !view.active)
        return; // Hold the exact stock pose until the player moves the camera.
    if ((input || view.active) && !orbit.moved) {
        native.invoke_void(CAMERA::SET_CAM_NEAR_CLIP, orbit.camera, near_clip);
        orbit.moved = true;
    }
    orbit.yaw = std::remainder(orbit.yaw - yaw_delta, turn);
    if (std::abs(pitch_delta) > 0.0001f)
        orbit.pitch = std::clamp(orbit.pitch + pitch_delta, std::min(-0.25f, old_pitch),
                                std::max(0.55f, old_pitch));
    if (std::abs(radius_delta) > 0.0001f)
        orbit.radius = std::clamp(orbit.radius + radius_delta, std::min(min_radius, old_radius),
                                  std::max(max_radius, old_radius));
    const Vec3 direction{std::sin(orbit.yaw) * std::cos(orbit.pitch),
                         -std::cos(orbit.yaw) * std::cos(orbit.pitch), std::sin(orbit.pitch)};
    const Vec3 desired{pivot.x + direction.x * orbit.radius,
                       pivot.y + direction.y * orbit.radius, pivot.z + direction.z * orbit.radius};
    const auto ray = vise::game::World(native).raycast(pivot, desired, int32_t{1 | 16 | 64}, orbit.actor);
    if (!ray) {
        orbit.yaw = old_yaw;
        orbit.pitch = old_pitch;
        orbit.radius = old_radius;
        return;
    }
    const float distance = ray->hit
        ? std::hypot(ray->coords.x - pivot.x, ray->coords.y - pivot.y, ray->coords.z - pivot.z) - wall_gap
        : orbit.radius;
    // Keep tracking the requested angle when there is no room at that instant.
    // The last unobstructed view stays in place until the requested arc clears.
    if (distance <= near_clip || !std::isfinite(distance))
        return;
    const Vec3 position{pivot.x + direction.x * distance,
                        pivot.y + direction.y * distance, pivot.z + direction.z * distance};
    const Vec3 rotation{-orbit.pitch, orbit.roll, std::remainder(orbit.yaw + orbit.yaw_offset, turn)};
    native.invoke_void(CAMERA::SET_CAM_COORD, orbit.camera, position, false);
    native.invoke_void(CAMERA::SET_CAM_ROT, orbit.camera, rotation, int32_t{2}, false);
    // Use the ordinary pivot for discontinuity detection in either view.
    if (view.active)
        pivot.z += orbit.pivot_height - view.height;
    orbit.last_pivot = pivot;
}

} // namespace

void tick_shower_camera(vise::Host host, double delta, bool enabled) {
    const auto now = GetTickCount64();
    const NativeInvoker native(host);
    if (release_on_next_tick) {
        end_orbit(host);
        release_on_next_tick = orbit.camera >= 0;
        return;
    }
    if (!enabled || !shower_prompts(now)) {
        end_orbit(host, enabled ? "shower prompts ended" : "disabled");
        return;
    }
    if (native.call<bool>(ANIMSCENE::_IS_CUTSCENE_PLAYING) ||
        !native.call<bool>(CAMERA::IS_SCREEN_FADED_IN)) {
        end_orbit(host, "game camera transition");
        return;
    }
    const auto actor = native.call<vise::NativeHandle>(PLAYER::PLAYER_PED_ID);
    const auto position = actor.valid() ? native.try_call<Vec3>(ENTITY::GET_ENTITY_COORDS, actor, true)
                                        : std::nullopt;
    if (!position || !finite(*position) || (orbit.camera >= 0 && orbit.actor != actor)) {
        end_orbit(host);
        return;
    }
    if (orbit.camera < 0) {
        if (!host.is_menu_open() && now >= retry_after && !begin_orbit(host, native, actor, *position, now))
            retry_after = now + 500;
        return;
    }
    const Vec3 pivot{position->x, position->y, position->z + orbit.pivot_height};
    if (!native.call<bool>(CAMERA::IS_CAM_RENDERING, orbit.camera) ||
        std::hypot(pivot.x - orbit.last_pivot.x, pivot.y - orbit.last_pivot.y,
                   pivot.z - orbit.last_pivot.z) > 0.8f) {
        if (now - orbit.started > 150)
            end_orbit(host, "game reclaimed the camera");
        return;
    }
    if (foreground_game() && !host.is_menu_open()) {
        bind_mouse();
        const auto direct_zoom = controller_zoom();
        const auto zoom_direction = direct_zoom ? direct_zoom :
            int(input_axis(native, zoom_out) > 0.5f) - int(input_axis(native, zoom_in) > 0.5f);
        const bool editing = tick_shower_grooming(host, game_ui, actor, zoom_direction);
        switch_view(native, editing);
        update_orbit(native, pivot, static_cast<float>(std::clamp(delta, 0.0, 0.05)), editing ? 0 : zoom_direction);
    } else {
        stop_shower_grooming(host, game_ui);
        switch_view(native, false);
        if (mouse_hook)
            discard_mouse();
    }
}

void stop_shower_camera(vise::Host host) {
    stop_shower_grooming(host, game_ui);
    view = {};
    discard_mouse();
    // VISE disables native calls before shutdown. If the pinned module is
    // reinitialized in the same game, release its camera on the first tick.
    release_on_next_tick = orbit.camera >= 0;
    game_ui = {};
}

} // namespace wardrobe
