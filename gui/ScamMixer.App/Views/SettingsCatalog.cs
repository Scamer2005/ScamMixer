using ScamMixer.App.Models;

namespace ScamMixer.App.Views;

public sealed record OptionItem<T>(string Label, T Value);

public static class SettingsCatalog
{
    public static IReadOnlyList<OptionItem<AppDesignTheme>> DesignThemes { get; } =
    [
        new("CraftAttack.one", AppDesignTheme.CraftAttackOne),
        new("Studio-Konsole", AppDesignTheme.StudioConsole)
    ];

    public static IReadOnlyList<OptionItem<uint>> SampleRates { get; } =
    [
        new("44.1 kHz", 44100),
        new("48.0 kHz (Empfohlen)", 48000),
        new("96.0 kHz", 96000),
        new("192.0 kHz", 192000)
    ];

    public static IReadOnlyList<OptionItem<LatencyPreset>> LatencyPresets { get; } =
    [
        new("Ultra Low (minimaler Puffer)", LatencyPreset.UltraLow),
        new("Low (Empfohlen)", LatencyPreset.Low),
        new("Balanced", LatencyPreset.Balanced),
        new("Stable (hohe Reserve)", LatencyPreset.Stable)
    ];

    public static IReadOnlyList<OptionItem<uint>> BufferSizes { get; } =
    [
        new("Automatisch (Preset)", 0),
        new("64 Samples", 64),
        new("96 Samples", 96),
        new("128 Samples", 128),
        new("192 Samples", 192),
        new("256 Samples", 256),
        new("384 Samples", 384),
        new("512 Samples", 512),
        new("1024 Samples", 1024)
    ];

    public static IReadOnlyList<OptionItem<AudioBackendMode>> BackendModes { get; } =
    [
        new("WASAPI Shared", AudioBackendMode.WasapiShared),
        new("WASAPI Exclusive", AudioBackendMode.WasapiExclusive),
        new("ASIO", AudioBackendMode.Asio)
    ];
}
