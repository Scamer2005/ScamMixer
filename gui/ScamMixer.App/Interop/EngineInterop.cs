using System.Runtime.InteropServices;

namespace ScamMixer.App.Interop;

public static class EngineNative
{
    private const string DllName = "ScamMixer.Engine.dll";
    public const int MaxInputs = 4;
    public const int MaxOutputs = 2;
    public const int DeviceIdLen = 256;
    public const int DeviceNameLen = 128;

    [StructLayout(LayoutKind.Sequential, Pack = 8, CharSet = CharSet.Unicode)]
    public struct SmDeviceInfo
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = DeviceIdLen)]
        public string Id;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = DeviceNameLen)]
        public string Name;
        public uint Direction;
        public uint BackendMode;
        public uint DefaultSampleRate;
        public uint Channels;
        public uint IsDefault;
        public uint IsVirtualScamMixer;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct SmChannelTelemetry
    {
        public float PeakLeft;
        public float PeakRight;
        public float RmsLeft;
        public float RmsRight;
        public uint Clipped;
        public uint ConnectionState;
        public uint ActualSampleRate;
        public uint ActualChannels;
        public uint BufferFrames;
        public uint BackendMode;
        public double LatencyMs;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct SmTelemetrySnapshot
    {
        public uint Version;
        public uint Reserved;
        public ulong Sequence;
        public uint EngineRunning;
        public uint MasterSampleRate;
        public uint ConfiguredBufferFrames;
        public uint LatencyPreset;
        public ulong XrunCount;
        public double CpuLoadPercent;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = MaxInputs)]
        public SmChannelTelemetry[] Inputs;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = MaxOutputs)]
        public SmChannelTelemetry[] Outputs;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct SmTelemetrySnapshotRaw
    {
        public uint Version;
        public uint Reserved;
        public ulong Sequence;
        public uint EngineRunning;
        public uint MasterSampleRate;
        public uint ConfiguredBufferFrames;
        public uint LatencyPreset;
        public ulong XrunCount;
        public double CpuLoadPercent;
        public SmChannelTelemetry Input0;
        public SmChannelTelemetry Input1;
        public SmChannelTelemetry Input2;
        public SmChannelTelemetry Input3;
        public SmChannelTelemetry Output0;
        public SmChannelTelemetry Output1;

        public readonly SmChannelTelemetry GetInput(int index) => index switch
        {
            0 => Input0,
            1 => Input1,
            2 => Input2,
            _ => Input3
        };

        public readonly SmChannelTelemetry GetOutput(int index) => index == 0 ? Output0 : Output1;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8, CharSet = CharSet.Unicode)]
    public struct SmInputConfig
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = DeviceIdLen)]
        public string DeviceId;
        public uint Enabled;
        public uint Muted;
        public uint Solo;
        public uint BackendMode;
        public float GainDb;
        public uint RouteToHw;
        public uint RouteToVirtual;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8, CharSet = CharSet.Unicode)]
    public struct SmOutputConfig
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = DeviceIdLen)]
        public string DeviceId;
        public uint Enabled;
        public uint Muted;
        public uint BackendMode;
        public float GainDb;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8, CharSet = CharSet.Unicode)]
    public struct SmEngineConfig
    {
        public uint SampleRate;
        public uint LatencyPreset;
        public uint CustomBufferFrames;
        public uint AutoDetectDevices;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = MaxInputs)]
        public SmInputConfig[] Inputs;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = MaxOutputs)]
        public SmOutputConfig[] Outputs;
    }

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern nint SmEngine_Create();

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_Destroy(nint handle);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern int SmEngine_Start(nint handle, ref SmEngineConfig config);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_Stop(nint handle);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern int SmEngine_ApplyConfig(nint handle, ref SmEngineConfig config);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetInputEnabled(nint handle, uint index, uint enabled);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetInputGainDb(nint handle, uint index, float gainDb);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetInputMute(nint handle, uint index, uint muted);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetInputSolo(nint handle, uint index, uint solo);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetInputRouting(nint handle, uint index, uint outputIndex, uint enabled);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetOutputEnabled(nint handle, uint index, uint enabled);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetOutputGainDb(nint handle, uint index, float gainDb);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_SetOutputMute(nint handle, uint index, uint muted);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern uint SmEngine_GetDevices(nint handle, [Out] SmDeviceInfo[] outDevices, uint maxCount);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern void SmEngine_RefreshDevices(nint handle);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern ulong SmEngine_GetDeviceChangeCounter(nint handle);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall)]
    public static extern int SmEngine_ReadTelemetry(nint handle, out SmTelemetrySnapshot outSnapshot);

    [DllImport(DllName, CallingConvention = CallingConvention.StdCall, EntryPoint = "SmEngine_ReadTelemetry")]
    public static extern int SmEngine_ReadTelemetryRaw(nint handle, out SmTelemetrySnapshotRaw outSnapshot);
}
