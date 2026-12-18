#pragma once

namespace isola {

    /// Keyboard keys (US layout positions). The values match GLFW's key codes.
    // clang-format off: the keys are packed in rows by hand
    enum class Key : int {
        Unknown = -1,
        Space = 32,
        Apostrophe = 39, Comma = 44, Minus = 45, Period = 46, Slash = 47,
        Num0 = 48, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
        Semicolon = 59, Equal = 61,
        A = 65, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
        LeftBracket = 91, Backslash = 92, RightBracket = 93, GraveAccent = 96,
        Escape = 256, Enter, Tab, Backspace, Insert, Delete,
        Right = 262, Left, Down, Up, PageUp, PageDown, Home, End,
        CapsLock = 280, ScrollLock, NumLock, PrintScreen, Pause,
        F1 = 290, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
        LeftShift = 340, LeftControl, LeftAlt, LeftSuper, RightShift, RightControl, RightAlt, RightSuper,
    };
    // clang-format on

    enum class KeyAction : int { Release = 0, Press = 1, Repeat = 2 };

}  // namespace isola
