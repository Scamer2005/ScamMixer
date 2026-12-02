using System.Text.Json.Serialization;

namespace ScamMixer.App.Models;

public enum LatencyPreset : uint
{
    UltraLow = 0,
    Low = 1,
    Balanced = 2,
    Stable = 3
}

public enum AudioBackendMode : uint
{
    WasapiShared = 0,
    WasapiExclusive = 1,
    Asio = 2
}

public enum DeviceConnectionState : uint
{
    Unassigned = 0,
    Connected = 1,
    Disconnected = 2,
    Reconnecting = 3,
    Error = 4
}

public enum EndpointDirection : uint
{
    Capture = 0,
    Render = 1
}

public enum AppDesignTheme
{
    CraftAttackOne = 0,
    StudioConsole = 1
}

public sealed class AudioDeviceOption
{
    public string Id { get; set; } = string.Empty;
    public string Name { get; set; } = "(Nicht zugewiesen)";
    public EndpointDirection Direction { get; set; }
    public AudioBackendMode BackendMode { get; set; }
    public uint DefaultSampleRate { get; set; }
    public uint Channels { get; set; }
    public bool IsDefault { get; set; }
    public bool IsVirtualScamMixer { get; set; }

    public override string ToString() => Name;
}

public sealed class ChannelSettings
{
    public string DeviceId { get; set; } = string.Empty;
    public bool Enabled { get; set; }
    public bool Muted { get; set; }
    public bool Solo { get; set; }
    public AudioBackendMode BackendMode { get; set; } = AudioBackendMode.WasapiShared;
    public float GainDb { get; set; } = 0.0f;
    public bool RouteToHw { get; set; } = true;
    public bool RouteToVirtual { get; set; } = true;
}

public sealed class OutputSettings
{
    public string DeviceId { get; set; } = string.Empty;
    public bool Enabled { get; set; } = true;
    public bool Muted { get; set; }
    public AudioBackendMode BackendMode { get; set; } = AudioBackendMode.WasapiShared;
    public float GainDb { get; set; } = 0.0f;
}

public sealed class AppSettings
{
    public uint SampleRate { get; set; } = 48000;
    public LatencyPreset LatencyPreset { get; set; } = LatencyPreset.Low;
    public uint CustomBufferFrames { get; set; } = 0; // 0 = preset
    public bool AutoDetectDevices { get; set; } = true;
    public bool AutostartWithWindows { get; set; } = false;
    public bool MinimizeToTray { get; set; } = true;
    public bool StartMinimized { get; set; } = false;
    public AppDesignTheme DesignTheme { get; set; } = AppDesignTheme.CraftAttackOne;

    public List<ChannelSettings> Inputs { get; set; } =
    [
        new ChannelSettings { Enabled = true, GainDb = 0.0f },  // HW Input 1
        new ChannelSettings { Enabled = false, GainDb = 0.0f }, // HW Input 2
        new ChannelSettings { Enabled = false, GainDb = 0.0f }, // HW Input 3
        new ChannelSettings { Enabled = true, GainDb = 0.0f }   // Virtual ScamMixer Input
    ];

    public List<OutputSettings> Outputs { get; set; } =
    [
        new OutputSettings { Enabled = true, GainDb = 0.0f },   // HW Output
        new OutputSettings { Enabled = true, GainDb = 0.0f }    // Virtual ScamMixer Out
    ];

    [JsonIgnore]
    public bool IsValid => Inputs.Count == 4 && Outputs.Count == 2;
}
