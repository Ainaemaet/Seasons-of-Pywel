#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <Xinput.h>
#include <imgui.h>

#include "almanac_gamepad_windows.hpp"
#include "almanac_imgui_frame.hpp"
#include "almanac_input.hpp"
#include "almanac_keyboard_windows.hpp"
#include "almanac_window_input.hpp"
#include "native_controller.hpp"

#include <atomic>
#include <cstring>
#include <iostream>
#include <thread>
#include <stdexcept>

namespace {

using namespace pywel::menu;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct CpuDrawSink {
    ImGuiContext* context = nullptr;
    unsigned frames = 0;
    unsigned texture_requests = 0;
    bool valid = true;
    bool upload_finished = false;
    bool simulate_update = false;
    bool accept = true;

    static bool observe(void* pointer, std::span<ImTextureData* const> textures) noexcept
    {
        auto& sink = *static_cast<CpuDrawSink*>(pointer);
        sink.valid &= ImGui::GetCurrentContext() == sink.context;
        for (auto* texture : textures) {
            if (sink.simulate_update && texture->Status == ImTextureStatus_OK) {
                texture->SetStatus(ImTextureStatus_WantUpdates);
            }
            switch (texture->Status) {
            case ImTextureStatus_WantCreate:
                sink.valid &= texture->Width > 0 && texture->Height > 0 && texture->GetPixels();
                ++sink.texture_requests;
                if (sink.upload_finished) {
                    texture->SetTexID(1);
                    texture->SetStatus(ImTextureStatus_OK);
                }
                break;
            case ImTextureStatus_WantUpdates:
                sink.valid &= texture->GetTexID() != ImTextureID_Invalid;
                ++sink.texture_requests;
                if (sink.upload_finished) {
                    texture->SetStatus(ImTextureStatus_OK);
                }
                break;
            default:
                break;
            }
        }
        return sink.valid;
    }

    static bool consume(void* pointer, const AlmanacD3D12Target& target, ImDrawData& draw) noexcept
    {
        auto& sink = *static_cast<CpuDrawSink*>(pointer);
        ++sink.frames;
        const auto& io = ImGui::GetIO();
        sink.valid &= ImGui::GetCurrentContext() == sink.context && draw.Valid && !draw.Textures
            && draw.DisplaySize.x == static_cast<float>(target.width)
            && draw.DisplaySize.y == static_cast<float>(target.height)
            && io.DeltaTime > 0.0f && io.DeltaTime <= 0.1f && !io.IniFilename && !io.LogFilename
            && draw.CmdListsCount > 0 && draw.TotalVtxCount > 0 && draw.TotalIdxCount > 0;
        for (const auto* list : draw.CmdLists) {
            for (const auto& cmd : list->CmdBuffer) {
                if (cmd.ElemCount != 0) {
                    sink.valid &= cmd.GetTexID() != ImTextureID_Invalid;
                }
            }
        }
        return sink.accept && sink.valid;
    }
};

void check_imgui_frame()
{
    auto* unrelated = ImGui::CreateContext();
    struct DestroyContext {
        ImGuiContext* context;
        ~DestroyContext() { ImGui::DestroyContext(context); }
    } destroy{unrelated};

    using Result = AlmanacRecordResult;
    CpuDrawSink sink;
    {
        AlmanacImGuiFrame frame{GetModuleHandleW(nullptr), CpuDrawSink::observe, CpuDrawSink::consume, &sink};
        auto* commands = reinterpret_cast<ID3D12GraphicsCommandList*>(0x1000);
        AlmanacD3D12Target target{commands, 0, 1920, 1080, 28};
        require(AlmanacImGuiFrame::draw(nullptr, target) == Result::failed
                && AlmanacImGuiFrame::draw(&frame, target) == Result::failed,
                "uninitialized frame reached the renderer");
        require(frame.initialize() && !frame.initialize() && frame.context() != unrelated,
                "private ImGui context was not created exactly once");
        require(ImGui::GetCurrentContext() == unrelated, "setup replaced the caller context");
        sink.context = frame.context();
        ImGui::SetCurrentContext(sink.context);
        const auto& platform = ImGui::GetPlatformIO();
        const bool atlas_dimensions_match = platform.Renderer_TextureMaxWidth == AlmanacD3D12FontUpload::max_dimension
            && platform.Renderer_TextureMaxHeight == AlmanacD3D12FontUpload::max_dimension;
        ImGui::SetCurrentContext(unrelated);
        require(atlas_dimensions_match, "atlas dimensions did not match the uploader");
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::deferred && sink.valid
                && sink.frames == 0 && sink.texture_requests > 0, "pending font texture reached the draw sink");
        require(ImGui::GetCurrentContext() == unrelated, "deferred draw replaced the caller context");
        sink.upload_finished = true;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::recorded && sink.valid && sink.frames == 1,
                "completed font upload did not allow drawing");
        require(ImGui::GetCurrentContext() == unrelated, "successful draw replaced the caller context");

        sink.simulate_update = true;
        sink.upload_finished = false;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::deferred && sink.frames == 1,
                "pending update reached the sink with its existing texture ID");
        sink.simulate_update = false;
        sink.upload_finished = true;
        target.width = 960;
        target.height = 540;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::recorded && sink.valid && sink.frames == 2,
                "completed update did not resume drawing at the new size");
        sink.accept = false;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::failed && sink.frames == 3,
                "renderer refusal was lost");
        require(ImGui::GetCurrentContext() == unrelated, "failed draw replaced the caller context");
        target.width = 0;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::failed && sink.frames == 3,
                "empty target was rendered");
    }
    require(ImGui::GetCurrentContext() == unrelated, "closing the Almanac destroyed another context");
}

class InputReplay {
public:
    InputReplay() : previous_(ImGui::GetCurrentContext()), context_(ImGui::CreateContext())
    {
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = {960, 540};
        io.DeltaTime = 1.0f / 60.0f;
        io.ConfigInputTrickleEventQueue = false;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        io.ConfigNavCursorVisibleAlways = true;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    }

    ~InputReplay()
    {
        ImGui::DestroyContext(context_);
        ImGui::SetCurrentContext(previous_);
    }

    template<typename Input>
    bool begin(Input& input)
    {
        const bool focused = input.apply(ImGui::GetIO());
        ImGui::NewFrame();
        return focused;
    }

private:
    ImGuiContext* previous_;
    ImGuiContext* context_;
};

void check_focused_input()
{
    constexpr std::uint64_t window = 0x1234;
    using Key = AlmanacKey;
    InputReplay replay;
    AlmanacInput input{window};
    require(!input.set_focus(window + 1, true) && !input.set_open(window, true)
            && !input.key(window, Key::enter, true), "input was captured before the menu was ready");
    input.set_renderer_ready(true);
    const std::array held{Key::enter, Key::tab};
    require(input.set_focus(window, true, held) && input.set_open(window, true) && input.visible(),
            "focused menu could not open");
    require(!input.key(window + 1, Key::down, true) && !input.key(window, Key::tab, true)
            && !input.key(window, Key::tab, false) && !input.key(window, Key::enter, false),
            "a held or foreign key was redirected while opening");
    require(!input.key(window, static_cast<Key>(255), true) && input.key(window, Key::down, true)
            && input.key(window, Key::down, true), "active input did not preserve key ownership");
    require(input.key(window, Key::one, true) && !input.text(window + 1, Key::one, U'8')
            && !input.text(window, Key::two, U'8') && input.text(window, Key::one, U'1'),
            "typed text was accepted without a menu-owned key");
    require(input.key(window, Key::shift, true), "keyboard modifier was not captured");
    require(replay.begin(input), "opening the menu did not request ImGui focus");
    const auto& io = ImGui::GetIO();
    require(ImGui::IsKeyDown(ImGuiKey_DownArrow) && !ImGui::IsKeyDown(ImGuiKey_Enter)
            && io.KeyShift && io.InputQueueCharacters.Size == 1 && io.InputQueueCharacters[0] == '1',
            "keyboard input was not delivered to the ImGui frame");
    ImGui::EndFrame();

    require(input.set_open(window, false) && input.key(window, Key::down, false)
            && input.key(window, Key::shift, false) && input.key(window, Key::one, false)
            && !input.key(window, Key::down, true),
            "closing passed captured key releases to the game or swallowed a new gameplay press");
    replay.begin(input);
    require(!ImGui::IsKeyDown(ImGuiKey_DownArrow) && !io.KeyShift && io.AppFocusLost,
            "closed menu retained keyboard focus or held input");
    ImGui::EndFrame();

    require(input.set_open(window, true) && !input.key(window, Key::down, false)
            && input.key(window, Key::right, true) && input.set_focus(window, false)
            && !input.visible(), "focus loss did not hide the open menu");
    require(input.set_focus(window, true, {}) && input.visible(), "focus regain did not reconcile released keys");
    require(replay.begin(input) && !ImGui::IsKeyDown(ImGuiKey_RightArrow) && !io.AppFocusLost,
            "stale keys were replayed after focus returned");
    ImGui::EndFrame();
    require(input.key(window, Key::right, true), "a released key did not rearm after focus returned");
    input.set_renderer_ready(false);
    require(!input.visible() && input.key(window, Key::right, false) && !input.key(window, Key::right, true),
            "renderer failure lost the paired release or captured another press");
}

void check_controller_and_overflow()
{
    constexpr std::uint64_t window = 0x5678;
    using Key = AlmanacKey;
    InputReplay replay;
    AlmanacInput input{window};
    input.set_renderer_ready(true);
    require(input.set_focus(window, true) && input.set_open(window, true)
            && !input.key(window, Key::pad_accept, true), "a disconnected controller was captured");
    const std::array held{Key::pad_accept};
    require(input.set_controller(window, true, held) && !input.key(window, Key::pad_accept, true)
            && !input.key(window, Key::pad_accept, false) && input.key(window, Key::pad_accept, true)
            && input.key(window, Key::pad_left, true), "controller connection did not seed held buttons");
    replay.begin(input);
    const auto& io = ImGui::GetIO();
    require((io.BackendFlags & ImGuiBackendFlags_HasGamepad)
            && ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown) && ImGui::IsKeyDown(ImGuiKey_GamepadDpadLeft),
            "controller navigation was not delivered");
    ImGui::EndFrame();
    require(input.set_controller(window, false) && !input.key(window, Key::pad_accept, false),
            "controller disconnect left a routed button");
    replay.begin(input);
    require(!(io.BackendFlags & ImGuiBackendFlags_HasGamepad) && !ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown)
            && !ImGui::IsKeyDown(ImGuiKey_GamepadDpadLeft), "controller disconnect left stale ImGui state");
    ImGui::EndFrame();

    for (unsigned i = 0; i < 33; ++i) {
        require(input.key(window, Key::up, true) && input.key(window, Key::up, false),
                "queue overflow changed ownership");
    }
    require(input.key(window, Key::enter, true), "overflow passed an owned press to gameplay");
    replay.begin(input);
    require(!ImGui::IsKeyDown(ImGuiKey_Enter) && !ImGui::IsKeyDown(ImGuiKey_UpArrow),
            "overflow delivered a partial key sequence");
    ImGui::EndFrame();
    require(input.key(window, Key::enter, false) && input.key(window, Key::left, true),
            "post-overflow release was lost or new input did not resume");
    replay.begin(input);
    require(ImGui::IsKeyDown(ImGuiKey_LeftArrow), "fresh input was lost after the overflow reset");
    ImGui::EndFrame();
}

void check_copied_keyboard_messages()
{
    using Key = AlmanacKey;
    constexpr std::uint32_t previous = 1u << 30;
    constexpr std::uint32_t release = 1u << 31;
    constexpr auto key = [](std::uint32_t message, std::uintptr_t code, std::uint32_t scan,
                            std::uint32_t state = 0) {
        return decode_almanac_key_message(message, code, (scan << 16) | state | 1u);
    };
    const auto left_shift = key(WM_KEYDOWN, VK_SHIFT, 0x2a);
    const auto right_shift = key(WM_KEYDOWN, VK_SHIFT, 0x36);
    const auto left_ctrl = key(WM_KEYDOWN, VK_CONTROL, 0x1d);
    const auto right_ctrl = key(WM_KEYDOWN, VK_CONTROL, 0x11d);
    require(left_shift && right_shift && left_shift->key == Key::shift && right_shift->key == Key::shift
            && left_shift->scan == 0x2a && right_shift->scan == 0x36,
            "physical Shift keys lost their distinct scan codes");
    require(left_ctrl && right_ctrl && left_ctrl->key == Key::control && right_ctrl->key == Key::control
            && left_ctrl->scan == 0x1d && right_ctrl->scan == 0x11d,
            "extended flag no longer distinguishes the Ctrl keys");
    const auto press = key(WM_KEYDOWN, '1', 0x2);
    const auto repeat = key(WM_KEYDOWN, '1', 0x2, previous);
    const auto up = key(WM_KEYUP, '1', 0x2, previous | release);
    const auto numpad = key(WM_KEYDOWN, VK_NUMPAD1, 0x4f);
    require(press && repeat && up && numpad && press->key == Key::one && numpad->key == Key::one
            && press->scan != numpad->scan && repeat->scan == press->scan && up->scan == press->scan
            && press->down && !press->repeat && repeat->down && repeat->repeat && !up->down && !up->repeat,
            "copied key repeat, release or numpad identity was lost");
    const auto changed = key(WM_KEYUP, VK_CLEAR, 0x4f, previous | release);
    require(changed && !changed->key && changed->scan == numpad->scan,
            "unmapped release no longer preserves the pressed key's scan");
    const auto unmapped = key(WM_KEYDOWN, VK_F4, 0x3e);
    require(unmapped && !unmapped->key, "an unsupported control was given an Almanac key");
    require(!key(WM_SYSKEYDOWN, VK_ESCAPE, 0x1) && !key(WM_SYSKEYUP, VK_ESCAPE, 0x1, previous | release)
            && !key(WM_CHAR, '1', 0x2)
            && !key(WM_KEYDOWN, VK_TAB, 0) && !key(WM_KEYDOWN, VK_TAB, 0xf, previous | release)
            && !key(WM_KEYUP, VK_TAB, 0xf, release) && !key(WM_KEYUP, VK_TAB, 0xf, previous),
            "unsupported or inconsistent copied input was normalized");
}

void check_physical_keyboard_ownership()
{
    using Key = AlmanacKey;
    constexpr std::uint64_t window = 0x8abc;
    const AlmanacKeyboardEvent left_ctrl{Key::control, 0x1d, true, false};
    const AlmanacKeyboardEvent right_ctrl{Key::control, 0x11d, true, false};
    const AlmanacKeyboardEvent left_up{std::nullopt, 0x1d, false, false};
    const AlmanacKeyboardEvent right_up{std::nullopt, 0x11d, false, false};
    const AlmanacKeyboardEvent keypad{Key::one, 0x4f, true, false};
    const AlmanacKeyboardEvent changed_up{Key::end, 0x4f, false, false};
    InputReplay replay;
    AlmanacInput input{window};
    AlmanacKeyboard keyboard{input, window};
    input.set_renderer_ready(true);
    require(keyboard.focus(window, true) && !keyboard.route(window, left_ctrl)
            && input.set_open(window, true) && !keyboard.route(window, right_ctrl)
            && !keyboard.route(window, left_up) && !keyboard.route(window, right_up),
            "opening stole a previously held logical modifier");
    require(keyboard.route(window, left_ctrl) && keyboard.route(window, right_ctrl)
            && !keyboard.route(window + 1, left_up) && keyboard.route(window, left_up),
            "physical modifier aliases did not retain their press ownership");
    replay.begin(input);
    require(ImGui::GetIO().KeyCtrl, "releasing one Ctrl key released a still-held Ctrl alias");
    ImGui::EndFrame();
    require(keyboard.route(window, right_up), "last Ctrl release escaped capture");
    replay.begin(input);
    require(!ImGui::GetIO().KeyCtrl, "last Ctrl release left the menu modifier held");
    ImGui::EndFrame();

    require(keyboard.route(window, keypad) && keyboard.route(window, changed_up),
            "a keypad virtual-key change lost the original physical release");
    require(!keyboard.route(window, {Key::tab, 0xf, true, true}),
            "an unseen autorepeat was captured without its press");
    require(keyboard.route(window, left_ctrl) && input.set_open(window, false)
            && keyboard.route(window, left_up) && !keyboard.route(window, right_ctrl),
            "closing did not preserve a captured release or pass a new gameplay press");
    require(!keyboard.route(window, right_up) && input.set_open(window, true)
            && keyboard.route(window, left_ctrl) && keyboard.focus(window, false),
            "focus fixture failed to retain the captured physical key");
    const std::array retained{left_ctrl};
    const std::array duplicate{left_ctrl, left_ctrl};
    const std::array disconnected_pad{Key::pad_accept};
    require(!keyboard.focus(window, true, duplicate)
            && !keyboard.focus(window, true, retained, disconnected_pad) && !input.visible(),
            "an invalid focus snapshot partially reopened the menu");
    require(keyboard.focus(window, true, retained) && keyboard.route(window, left_up),
            "focus regain lost the owner of a still-held physical press");

    require(keyboard.route(window, left_ctrl) && keyboard.focus(window, false),
            "focus replacement fixture did not capture Ctrl");
    const std::array replaced{right_ctrl};
    require(keyboard.focus(window, true, replaced) && !keyboard.route(window, right_up),
            "a different Ctrl key pressed away from the menu inherited old capture");
    require(keyboard.route(window, right_ctrl), "fresh physical input did not resume after focus reconciliation");
    input.set_renderer_ready(false);
    require(keyboard.route(window, right_up) && !keyboard.route(window, left_ctrl),
            "renderer retirement lost a captured physical release");
}

void check_window_input_handoff()
{
    constexpr std::uint64_t window = 0xa345;
    const AlmanacKeyboardEvent shift{AlmanacKey::shift, 0x2a, true, false};
    const AlmanacKeyboardEvent shift_up{std::nullopt, 0x2a, false, false};
    const AlmanacKeyboardEvent one{AlmanacKey::one, 0x2, true, false};
    const AlmanacKeyboardEvent one_up{std::nullopt, 0x2, false, false};
    InputReplay replay;
    AlmanacWindowInput input{window};
    input.set_renderer_ready(true);
    require(input.set_focus(window, true) && input.set_open(window, true)
            && input.keyboard(window, shift), "window input fixture could not capture a modifier");
    replay.begin(input);
    require(ImGui::GetIO().KeyShift, "window input did not reach the private ImGui frame");
    ImGui::EndFrame();
    input.controller(window, 0);
    replay.begin(input);
    require(ImGui::GetIO().KeyShift, "controller connection discarded a held keyboard modifier");
    ImGui::EndFrame();
    input.disconnect_controller(window);
    require(input.keyboard(window, shift_up), "disconnect lost the captured modifier release");

    std::atomic<bool> done{false};
    std::atomic<bool> valid{true};
    std::thread producer([&] {
        for (unsigned index = 0; index < 1000; ++index) {
            if (!input.keyboard(window, one) || !input.keyboard(window, one_up)
                || input.keyboard(window + 1, one)) {
                valid.store(false);
            }
        }
        done.store(true);
    });
    do {
        replay.begin(input);
        ImGui::EndFrame();
    } while (!done.load());
    producer.join();
    replay.begin(input);
    require(valid.load() && !ImGui::IsKeyDown(ImGuiKey_1) && !ImGui::GetIO().KeyShift,
            "concurrent input transfer lost ownership or left a key held");
    ImGui::EndFrame();
    require(input.keyboard(window, one) && input.set_open(window, false)
            && input.keyboard(window, one_up) && !input.keyboard(window, one),
            "window input closing changed the owner of a paired release");
}

void check_native_controller_poll()
{
    static_assert(sizeof(XINPUT_STATE) == 16 && XUSER_MAX_COUNT == 4);
    static_assert(ERROR_DEVICE_NOT_CONNECTED == 0x48f);
    const AlmanacControllerIdentity selected{0x10000, 7, 2};
    std::array<std::uint8_t, 0x24> producer{};
    std::memcpy(producer.data() + 0x20, &selected.user_index, sizeof(selected.user_index));
    std::array<std::uint8_t, 16> state{0x44, 0x33, 0x22, 0x11, 0x1, 0x10,
                                      0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0, 0x25, 0x46};
    NativeAlmanacControllerPoll poll{
        {selected.generation, {selected.producer, producer}},
        {selected.generation, {selected.producer, producer}},
        0x30d6c87, 0x30d6c8d, selected.user_index, 0, 0x20000, {0x20000, state},
    };
    const auto match = match_almanac_controller_poll(selected, poll);
    require(match && match->state && *match->state == state
            && match->source.producer == selected.producer
            && match->source.generation == selected.generation
            && match->source.user_index == selected.user_index,
            "the selected native poll did not retain the full packet");
    for (unsigned defect = 0; defect < 9; ++defect) {
        auto bad = poll;
        switch (defect) {
        case 0: ++bad.before.generation; break;
        case 1: ++bad.after.generation; break;
        case 2: ++bad.before.producer.address; break;
        case 3: ++bad.after.producer.address; break;
        case 4: ++bad.user_argument; break;
        case 5: bad.call_rva = 0x30da6a8; break;
        case 6: bad.return_rva = 0x30d7228; break;
        case 7: ++bad.output_argument; break;
        case 8: bad.output.bytes = std::span{state}.first(15); break;
        }
        require(!match_almanac_controller_poll(selected, bad),
                "a foreign, stale or partial native controller poll matched");
    }
    auto changed_producer = producer;
    changed_producer[0x20] = 3;
    poll.after.producer.bytes = changed_producer;
    require(!match_almanac_controller_poll(selected, poll),
            "controller selection changed across the poll without being refused");
    poll.after.producer.bytes = producer;
    poll.result = ERROR_DEVICE_NOT_CONNECTED;
    poll.output = {};
    poll.output_argument = 0;
    const auto missing = match_almanac_controller_poll(selected, poll);
    require(missing && !missing->state, "a qualified disconnect needed an undefined output packet");
    poll.result = ERROR_INVALID_PARAMETER;
    require(!match_almanac_controller_poll(selected, poll), "a failed poll became an input or disconnect sample");

    constexpr std::uint64_t window = 0xb456;
    AlmanacWindowInput input{window};
    input.set_renderer_ready(true);
    require(input.set_focus(window, true) && input.set_open(window, true)
            && !input.controller_poll(window, poll)
            && !input.set_controller_source(window + 1, selected)
            && input.set_controller_source(window, selected), "native source binding admitted another window");
    poll.result = ERROR_SUCCESS;
    poll.output_argument = 0x20000;
    poll.output = {0x20000, state};
    const auto initial = input.controller_poll(window, poll);
    require(initial && initial->state && *initial->state == state, "initial held controller buttons were masked");
    state[4] = 0;
    state[5] = 0;
    input.controller_poll(window, poll);
    state[4] = 1;
    state[5] = 0x10;
    const auto pressed = input.controller_poll(window, poll);
    auto masked = state;
    masked[4] = 0;
    masked[5] = 0;
    require(pressed && pressed->state && *pressed->state == masked
            && !input.controller_poll(window + 1, poll),
            "native button masking changed packet metadata, triggers or sticks");
    require(input.set_controller_source(window, AlmanacControllerIdentity{selected.producer, 8, 2})
            && !input.controller_poll(window, poll), "retired producer generation still supplied menu input");
}

void check_copied_gamepad()
{
    constexpr std::uint64_t window = 0x89ab;
    constexpr std::uint16_t held = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START;
    constexpr std::uint16_t gameplay = XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_LEFT_THUMB;
    constexpr std::uint16_t navigation = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_RIGHT_SHOULDER;
    InputReplay replay;
    AlmanacInput input{window};
    AlmanacGamepad gamepad{input, window};
    input.set_renderer_ready(true);
    require(input.set_focus(window, true) && input.set_open(window, true),
            "gamepad replay could not open");
    require(gamepad.route(window + 1, held) == held && gamepad.route(window, held) == held
            && gamepad.route(window, held) == held, "already-held game controls were masked");
    require(gamepad.route(window, gameplay) == gameplay
            && gamepad.route(window, gameplay | navigation) == gameplay
            && gamepad.route(window, gameplay | navigation) == gameplay, "menu buttons leaked to gameplay");
    gamepad.disconnect(window + 1);
    require(gamepad.route(window + 1, gameplay | navigation) == (gameplay | navigation)
            && gamepad.route(window, gameplay | navigation) == gameplay,
            "another window changed gamepad ownership");
    replay.begin(input);
    require(ImGui::IsKeyDown(ImGuiKey_GamepadDpadUp) && ImGui::IsKeyDown(ImGuiKey_GamepadR1)
            && !ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown), "copied buttons reached the wrong UI keys");
    ImGui::EndFrame();

    require(input.set_open(window, false) && gamepad.route(window, gameplay | navigation) == gameplay
            && gamepad.route(window, gameplay) == gameplay
            && gamepad.route(window, gameplay | navigation) == (gameplay | navigation),
            "the same held press did not stay with its original owner across closing");
    require(input.set_open(window, true) && gamepad.route(window, held) == XINPUT_GAMEPAD_START,
            "new press was not captured when reopening");
    gamepad.disconnect(window);
    replay.begin(input);
    require(!(ImGui::GetIO().BackendFlags & ImGuiBackendFlags_HasGamepad)
            && !ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown), "disconnect did not clear the copied controller");
    ImGui::EndFrame();
    require(gamepad.route(window, held) == held, "new controller inherited old ownership");
}

void check_controller_activation()
{
    constexpr std::uint64_t window = 0x9abc;
    InputReplay replay;
    AlmanacInput input{window};
    AlmanacGamepad gamepad{input, window};
    input.set_renderer_ready(true);
    require(input.set_focus(window, true) && gamepad.route(window, 0) == 0 && input.set_open(window, true),
            "controller activation fixture could not open");
    const auto draw = [&] {
        if (replay.begin(input)) {
            ImGui::SetNextWindowFocus();
        }
        ImGui::Begin("Almanac activation fixture");
        const bool activated = ImGui::Button("Confirm");
        ImGui::SetItemDefaultFocus();
        ImGui::End();
        ImGui::EndFrame();
        return activated;
    };
    require(!draw() && !draw(), "opening activated a control without input");
    require(gamepad.route(window, XINPUT_GAMEPAD_A) == 0, "menu did not own controller confirm");
    const bool pressed = draw();
    gamepad.route(window, 0);
    const bool released = draw();
    require(pressed != released, "controller confirm did not activate the focused control exactly once");
}

}  // namespace

int main()
try {
    check_imgui_frame();
    check_focused_input();
    check_controller_and_overflow();
    check_copied_keyboard_messages();
    check_physical_keyboard_ownership();
    check_window_input_handoff();
    check_native_controller_poll();
    check_copied_gamepad();
    check_controller_activation();
    std::cout << "Verified standalone Almanac texture deferral, draw lists, sizing, focused input and context isolation\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
