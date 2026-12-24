namespace MouseClickRecorder.Core;

public static class KeyNameResolver
{
    private static readonly Dictionary<int, string> NamedKeys = new()
    {
        // Control & editing
        [0x08] = "Backspace",
        [0x09] = "Tab",
        [0x0C] = "Clear",
        [0x0D] = "Enter",
        [0x13] = "Pause",
        [0x14] = "Caps Lock",
        [0x1B] = "Esc",
        [0x20] = "Space",
        [0x21] = "Page Up",
        [0x22] = "Page Down",
        [0x23] = "End",
        [0x24] = "Home",
        [0x25] = "Left",
        [0x26] = "Up",
        [0x27] = "Right",
        [0x28] = "Down",
        [0x29] = "Select",
        [0x2A] = "Print",
        [0x2C] = "Print Screen",
        [0x2D] = "Insert",
        [0x2E] = "Delete",
        [0x2F] = "Help",

        // Modifiers
        [0x10] = "Shift",
        [0x11] = "Ctrl",
        [0x12] = "Alt",
        [0x5B] = "Left Win",
        [0x5C] = "Right Win",
        [0x5D] = "Menu",
        [0xA0] = "Left Shift",
        [0xA1] = "Right Shift",
        [0xA2] = "Left Ctrl",
        [0xA3] = "Right Ctrl",
        [0xA4] = "Left Alt",
        [0xA5] = "Right Alt",

        // Locks
        [0x90] = "Num Lock",
        [0x91] = "Scroll Lock",

        // Numpad
        [0x6A] = "Numpad *",
        [0x6B] = "Numpad +",
        [0x6C] = "Numpad Sep",
        [0x6D] = "Numpad -",
        [0x6E] = "Numpad .",
        [0x6F] = "Numpad /",

        // Browser & media
        [0xA6] = "Browser Back",
        [0xA7] = "Browser Forward",
        [0xA8] = "Browser Refresh",
        [0xA9] = "Browser Stop",
        [0xAA] = "Browser Search",
        [0xAB] = "Browser Favorites",
        [0xAC] = "Browser Home",
        [0xAD] = "Volume Mute",
        [0xAE] = "Volume Down",
        [0xAF] = "Volume Up",
        [0xB0] = "Media Next",
        [0xB1] = "Media Prev",
        [0xB2] = "Media Stop",
        [0xB3] = "Media Play/Pause",
        [0xB4] = "Launch Mail",
        [0xB5] = "Media Select",
        [0xB6] = "Launch App 1",
        [0xB7] = "Launch App 2",

        // OEM punctuation (US layout)
        [0xBA] = ";",
        [0xBB] = "=",
        [0xBC] = ",",
        [0xBD] = "-",
        [0xBE] = ".",
        [0xBF] = "/",
        [0xC0] = "`",
        [0xDB] = "[",
        [0xDC] = "\\",
        [0xDD] = "]",
        [0xDE] = "'",
        [0xDF] = "OEM 8",
        [0xE2] = "OEM 102",

        // IME / special
        [0x15] = "IME Hangul",
        [0x19] = "IME Hanja",
        [0x1C] = "IME Convert",
        [0x1D] = "IME NonConvert",
        [0x5F] = "Sleep",
        [0xE5] = "IME Process",
        [0xF6] = "Attn",
        [0xF7] = "CrSel",
        [0xF8] = "ExSel",
        [0xFA] = "Play",
        [0xFB] = "Zoom"
    };

    private static readonly Dictionary<string, string> KeycapBadges = new(StringComparer.OrdinalIgnoreCase)
    {
        ["Backspace"] = "⌫",
        ["Enter"] = "↵",
        ["Tab"] = "⇥",
        ["Space"] = "␣",
        ["Esc"] = "ESC",
        ["Caps Lock"] = "⇪",
        ["Shift"] = "⇧",
        ["Left Shift"] = "L⇧",
        ["Right Shift"] = "R⇧",
        ["Ctrl"] = "CTL",
        ["Left Ctrl"] = "LCTL",
        ["Right Ctrl"] = "RCTL",
        ["Alt"] = "ALT",
        ["Left Alt"] = "LALT",
        ["Right Alt"] = "RALT",
        ["Left Win"] = "L⊞",
        ["Right Win"] = "R⊞",
        ["Menu"] = "☰",
        ["Up"] = "↑",
        ["Down"] = "↓",
        ["Left"] = "←",
        ["Right"] = "→",
        ["Page Up"] = "PGU",
        ["Page Down"] = "PGD",
        ["Insert"] = "INS",
        ["Delete"] = "DEL",
        ["Home"] = "HM",
        ["End"] = "END",
        ["Print Screen"] = "PRT",
        ["Scroll Lock"] = "SCR",
        ["Num Lock"] = "NUM",
        ["Pause"] = "PAU",
        ["Volume Mute"] = "🔇",
        ["Volume Down"] = "🔉",
        ["Volume Up"] = "🔊",
        ["Media Play/Pause"] = "⏯",
        ["Media Next"] = "⏭",
        ["Media Prev"] = "⏮",
        ["Media Stop"] = "⏹"
    };

    public static string GetKeyName(int vkCode)
    {
        // A-Z
        if (vkCode is >= 0x41 and <= 0x5A)
            return ((char)vkCode).ToString();

        // 0-9
        if (vkCode is >= 0x30 and <= 0x39)
            return ((char)vkCode).ToString();

        // F1-F24
        if (vkCode is >= 0x70 and <= 0x87)
            return $"F{vkCode - 0x6F}";

        // Numpad 0-9
        if (vkCode is >= 0x60 and <= 0x69)
            return $"Numpad {vkCode - 0x60}";

        if (NamedKeys.TryGetValue(vkCode, out string? name))
            return name;

        return $"Key 0x{vkCode:X2}";
    }

    public static string GetKeycapLabel(string keyName)
    {
        if (string.IsNullOrWhiteSpace(keyName))
            return "?";

        if (KeycapBadges.TryGetValue(keyName, out string? badge))
            return badge;

        if (keyName.StartsWith("Numpad ", StringComparison.OrdinalIgnoreCase))
            return "N" + keyName[7..];

        if (keyName.StartsWith("Key 0x", StringComparison.OrdinalIgnoreCase))
            return keyName[6..];

        if (keyName.Length <= 4)
            return keyName.ToUpperInvariant();

        return keyName[..4].ToUpperInvariant();
    }
}
