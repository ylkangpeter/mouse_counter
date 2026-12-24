using MouseClickRecorder.Core;
using Xunit;

namespace MouseClickRecorder.Tests;

public sealed class KeyNameResolverTests
{
    [Theory]
    [InlineData(0x41, "A")]
    [InlineData(0x5A, "Z")]
    [InlineData(0x30, "0")]
    [InlineData(0x39, "9")]
    [InlineData(0x70, "F1")]
    [InlineData(0x7B, "F12")]
    [InlineData(0x20, "Space")]
    [InlineData(0x0D, "Enter")]
    [InlineData(0x08, "Backspace")]
    [InlineData(0x24, "Home")]
    [InlineData(0xA0, "Left Shift")]
    [InlineData(0xA2, "Left Ctrl")]
    [InlineData(0xFE, "Key 0xFE")]
    public void GetKeyName_ReturnsReadableLabel(int vkCode, string expected)
    {
        Assert.Equal(expected, KeyNameResolver.GetKeyName(vkCode));
    }

    [Theory]
    [InlineData("Backspace", "⌫")]
    [InlineData("Enter", "↵")]
    [InlineData("Space", "␣")]
    [InlineData("Home", "HM")]
    [InlineData("A", "A")]
    [InlineData("Key 0xFE", "FE")]
    public void GetKeycapLabel_ReturnsCompactBadge(string keyName, string expected)
    {
        Assert.Equal(expected, KeyNameResolver.GetKeycapLabel(keyName));
    }
}
