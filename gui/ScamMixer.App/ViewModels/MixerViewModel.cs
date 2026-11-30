using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows.Threading;
using ScamMixer.App.Interop;
using ScamMixer.App.Models;
using ScamMixer.App.Services;

namespace ScamMixer.App.ViewModels;

public abstract class ObservableObject : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected bool SetProperty<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return false;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
        return true;
    }

    protected void OnPropertyChanged([CallerMemberName] string? name = null)
    {
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }
}

public sealed class ChannelStripViewModel : ObservableObject
{
    private readonly MixerViewModel _parent;
    private bool _isEnabled;
    private bool _isMuted;
    private bool _isSolo;
    private float _gainDb;
    private AudioDeviceOption? _selectedDevice;
    private AudioBackendMode _backendMode;
    private float _peakLeft;
    private float _peakRight;
    private bool _clipped;
    private DeviceConnectionState _connectionState;
    private string _statusText = "Nicht zugewiesen";
    private string _formatInfo = "—";
    private bool _suppressCallbacks;

    public ChannelStripViewModel(MixerViewModel parent, uint index, string title, bool isHardware)
    {
        _parent = parent;
        Index = index;
        Title = title;
        IsHardware = isHardware;
        ToggleEnabledCommand = new RelayCommand(() => IsEnabled = !IsEnabled);
        ToggleMuteCommand = new RelayCommand(() => IsMuted = !IsMuted);
        ToggleSoloCommand = new RelayCommand(() => IsSolo = !IsSolo);
    }

    public uint Index { get; }
    public string Title { get; }
    public bool IsHardware { get; }
    public ObservableCollection<AudioDeviceOption> AvailableDevices => _parent.CaptureDevices;

    public RelayCommand ToggleEnabledCommand { get; }
    public RelayCommand ToggleMuteCommand { get; }
    public RelayCommand ToggleSoloCommand { get; }

    public bool IsEnabled
    {
        get => _isEnabled;
        set
        {
            if (SetProperty(ref _isEnabled, value) && !_suppressCallbacks)
                _parent.OnChannelEnabledChanged(Index, value);
        }
    }

    public bool IsMuted
    {
        get => _isMuted;
        set
        {
            if (SetProperty(ref _isMuted, value) && !_suppressCallbacks)
                _parent.OnChannelMuteChanged(Index, value);
        }
    }

    public bool IsSolo
    {
        get => _isSolo;
        set
        {
            if (SetProperty(ref _isSolo, value) && !_suppressCallbacks)
                _parent.OnChannelSoloChanged(Index, value);
        }
    }

    public float GainDb
    {
        get => _gainDb;
        set
        {
            float clamped = Math.Clamp(value, -60.0f, 12.0f);
            if (SetProperty(ref _gainDb, clamped))
            {
                OnPropertyChanged(nameof(GainDbFormatted));
                if (!_suppressCallbacks)
                    _parent.OnChannelGainChanged(Index, clamped);
            }
        }
    }

    public string GainDbFormatted => GainDb <= -59.9f ? "-∞ dB" : $"{GainDb:+0.0;-0.0;0.0} dB";

    public AudioDeviceOption? SelectedDevice
    {
        get => _selectedDevice;
        set
        {
            if (SetProperty(ref _selectedDevice, value) && !_suppressCallbacks)
                _parent.OnChannelDeviceChanged(Index, value);
        }
    }

    public AudioBackendMode BackendMode
    {
        get => _backendMode;
        set
        {
            if (SetProperty(ref _backendMode, value) && !_suppressCallbacks)
                _parent.OnChannelBackendChanged(Index, value);
        }
    }

    public float PeakLeft { get => _peakLeft; private set => SetProperty(ref _peakLeft, value); }
    public float PeakRight { get => _peakRight; private set => SetProperty(ref _peakRight, value); }
    public bool Clipped { get => _clipped; private set => SetProperty(ref _clipped, value); }
    public DeviceConnectionState ConnectionState { get => _connectionState; private set => SetProperty(ref _connectionState, value); }
    public string StatusText { get => _statusText; private set => SetProperty(ref _statusText, value); }
    public string FormatInfo { get => _formatInfo; private set => SetProperty(ref _formatInfo, value); }

    public void LoadFromSettings(ChannelSettings cfg, AudioDeviceOption? matchedDevice)
    {
        _suppressCallbacks = true;
        _isEnabled = cfg.Enabled;
        _isMuted = cfg.Muted;
        _isSolo = cfg.Solo;
        _gainDb = cfg.GainDb;
        _backendMode = cfg.BackendMode;
        _selectedDevice = matchedDevice;
        OnPropertyChanged(string.Empty);
        _suppressCallbacks = false;
    }

    public void UpdateTelemetry(in EngineNative.SmChannelTelemetry t)
    {
        PeakLeft = PeakLeft * 0.45f + t.PeakLeft * 0.55f;
        PeakRight = PeakRight * 0.45f + t.PeakRight * 0.55f;
        Clipped = t.Clipped != 0;

        var state = (DeviceConnectionState)t.ConnectionState;
        ConnectionState = state;
        StatusText = state switch
        {
            DeviceConnectionState.Connected => IsHardware ? "Verbunden" : "Virtuell Aktiv",
            DeviceConnectionState.Disconnected => "Getrennt",
            DeviceConnectionState.Reconnecting => "Verbinde...",
            DeviceConnectionState.Error => "Treiberfehler",
            _ => IsEnabled ? "Warte auf Gerät" : "Deaktiviert"
        };

        FormatInfo = (state == DeviceConnectionState.Connected && t.ActualSampleRate > 0)
            ? $"{t.ActualSampleRate / 1000.0:0.#} kHz • {t.LatencyMs:0.0} ms"
            : "—";
    }
}

public sealed class OutputStripViewModel : ObservableObject
{
    private readonly MixerViewModel _parent;
    private bool _isEnabled;
    private bool _isMuted;
    private float _gainDb;
    private AudioDeviceOption? _selectedDevice;
    private AudioBackendMode _backendMode;
    private float _peakLeft;
    private float _peakRight;
    private bool _clipped;
    private DeviceConnectionState _connectionState;
    private string _statusText = "Bereit";
    private string _deviceInfoText = "—";
    private bool _suppressCallbacks;

    public OutputStripViewModel(MixerViewModel parent, uint index, string title, bool isHardware)
    {
        _parent = parent;
        Index = index;
        Title = title;
        IsHardware = isHardware;
        ToggleEnabledCommand = new RelayCommand(() => IsEnabled = !IsEnabled);
        ToggleMuteCommand = new RelayCommand(() => IsMuted = !IsMuted);
    }

    public uint Index { get; }
    public string Title { get; }
    public bool IsHardware { get; }
    public ObservableCollection<AudioDeviceOption> AvailableDevices => _parent.RenderDevices;

    public RelayCommand ToggleEnabledCommand { get; }
    public RelayCommand ToggleMuteCommand { get; }

    public bool IsEnabled
    {
        get => _isEnabled;
        set
        {
            if (SetProperty(ref _isEnabled, value) && !_suppressCallbacks)
                _parent.OnOutputEnabledChanged(Index, value);
        }
    }

    public bool IsMuted
    {
        get => _isMuted;
        set
        {
            if (SetProperty(ref _isMuted, value) && !_suppressCallbacks)
                _parent.OnOutputMuteChanged(Index, value);
        }
    }

    public float GainDb
    {
        get => _gainDb;
        set
        {
            float clamped = Math.Clamp(value, -60.0f, 12.0f);
            if (SetProperty(ref _gainDb, clamped))
            {
                OnPropertyChanged(nameof(GainDbFormatted));
                if (!_suppressCallbacks)
                    _parent.OnOutputGainChanged(Index, clamped);
            }
        }
    }

    public string GainDbFormatted => GainDb <= -59.9f ? "-∞ dB" : $"{GainDb:+0.0;-0.0;0.0} dB";

    public AudioDeviceOption? SelectedDevice
    {
        get => _selectedDevice;
        set
        {
            if (SetProperty(ref _selectedDevice, value) && !_suppressCallbacks)
                _parent.OnOutputDeviceChanged(Index, value);
        }
    }

    public AudioBackendMode BackendMode
    {
        get => _backendMode;
        set
        {
            if (SetProperty(ref _backendMode, value) && !_suppressCallbacks)
                _parent.OnOutputBackendChanged(Index, value);
        }
    }

    public float PeakLeft { get => _peakLeft; private set => SetProperty(ref _peakLeft, value); }
    public float PeakRight { get => _peakRight; private set => SetProperty(ref _peakRight, value); }
    public bool Clipped { get => _clipped; private set => SetProperty(ref _clipped, value); }
    public DeviceConnectionState ConnectionState { get => _connectionState; private set => SetProperty(ref _connectionState, value); }
    public string StatusText { get => _statusText; private set => SetProperty(ref _statusText, value); }
    public string DeviceInfoText { get => _deviceInfoText; private set => SetProperty(ref _deviceInfoText, value); }

    public void LoadFromSettings(OutputSettings cfg, AudioDeviceOption? matchedDevice)
    {
        _suppressCallbacks = true;
        _isEnabled = cfg.Enabled;
        _isMuted = cfg.Muted;
        _gainDb = cfg.GainDb;
        _backendMode = cfg.BackendMode;
        _selectedDevice = matchedDevice;
        OnPropertyChanged(string.Empty);
        _suppressCallbacks = false;
    }

    public void UpdateTelemetry(in EngineNative.SmChannelTelemetry t)
    {
        PeakLeft = PeakLeft * 0.45f + t.PeakLeft * 0.55f;
        PeakRight = PeakRight * 0.45f + t.PeakRight * 0.55f;
        Clipped = t.Clipped != 0;

        var state = (DeviceConnectionState)t.ConnectionState;
        ConnectionState = state;
        StatusText = state switch
        {
            DeviceConnectionState.Connected => IsHardware ? "Ausgang Aktiv" : "ScamMixer Out Aktiv",
            DeviceConnectionState.Disconnected => "Getrennt",
            DeviceConnectionState.Error => "Fehler",
            _ => IsEnabled ? "Kein Gerät" : "Ausgeschaltet"
        };

        if (state == DeviceConnectionState.Connected && t.ActualSampleRate > 0)
        {
            string modeLabel = ((AudioBackendMode)t.BackendMode) switch
            {
                AudioBackendMode.WasapiExclusive => "WASAPI Excl",
                AudioBackendMode.Asio => "ASIO",
                _ => "WASAPI Shared"
            };
            DeviceInfoText = $"{modeLabel} • {t.ActualSampleRate / 1000.0:0.#} kHz • {t.BufferFrames} smp ({t.LatencyMs:0.0} ms)";
        }
        else
        {
            DeviceInfoText = IsHardware ? "Wähle Ausgabegerät" : "Virtueller Treiber erforderlich";
        }
    }
}

public sealed class MixerViewModel : ObservableObject, IDisposable
{
    private readonly SettingsService _settingsService = new();
    private readonly TelemetryReader _telemetryReader = new();
    private readonly DispatcherTimer _telemetryTimer;
    private nint _engineHandle;
    private ulong _lastDeviceChangeCounter;

    private AppSettings _settings;
    private bool _isSettingsOpen;
    private bool _engineRunning;
    private uint _activeSampleRate = 48000;
    private uint _activeBufferFrames = 192;
    private double _cpuLoadPercent;
    private ulong _xrunCount;
    private string _latencySummary = "—";
    private string _engineStatusLabel = "Initialisiere...";

    public MixerViewModel()
    {
        _settings = _settingsService.Load();

        Inputs =
        [
            new ChannelStripViewModel(this, 0, "HARDWARE IN 1", true),
            new ChannelStripViewModel(this, 1, "HARDWARE IN 2", true),
            new ChannelStripViewModel(this, 2, "HARDWARE IN 3", true),
            new ChannelStripViewModel(this, 3, "SCAMMIXER INPUT", false)
        ];

        Outputs =
        [
            new OutputStripViewModel(this, 0, "HARDWARE OUT", true),
            new OutputStripViewModel(this, 1, "SCAMMIXER OUT", false)
        ];

        OpenSettingsCommand = new RelayCommand(() => IsSettingsOpen = true);
        CloseSettingsCommand = new RelayCommand(() => IsSettingsOpen = false);
        SaveSettingsCommand = new RelayCommand(SaveAndApplySettings);
        ResetDefaultsCommand = new RelayCommand(ResetToDefaults);
        RefreshDevicesCommand = new RelayCommand(RefreshDevices);
        RestartEngineCommand = new RelayCommand(RestartEngine);

        _telemetryTimer = new DispatcherTimer(DispatcherPriority.Render)
        {
            Interval = TimeSpan.FromMilliseconds(16) // ~60 Hz
        };
        _telemetryTimer.Tick += (_, _) => PollTelemetry();
    }

    public ObservableCollection<AudioDeviceOption> CaptureDevices { get; } = [];
    public ObservableCollection<AudioDeviceOption> RenderDevices { get; } = [];
    public ChannelStripViewModel[] Inputs { get; }
    public OutputStripViewModel[] Outputs { get; }

    public RelayCommand OpenSettingsCommand { get; }
    public RelayCommand CloseSettingsCommand { get; }
    public RelayCommand SaveSettingsCommand { get; }
    public RelayCommand ResetDefaultsCommand { get; }
    public RelayCommand RefreshDevicesCommand { get; }
    public RelayCommand RestartEngineCommand { get; }

    public bool IsSettingsOpen { get => _isSettingsOpen; set => SetProperty(ref _isSettingsOpen, value); }
    public bool EngineRunning { get => _engineRunning; private set => SetProperty(ref _engineRunning, value); }
    public string LatencySummary { get => _latencySummary; private set => SetProperty(ref _latencySummary, value); }
    public string EngineStatusLabel { get => _engineStatusLabel; private set => SetProperty(ref _engineStatusLabel, value); }

    public uint SelectedSampleRate
    {
        get => _settings.SampleRate;
        set { _settings.SampleRate = value; OnPropertyChanged(); }
    }

    public LatencyPreset SelectedLatencyPreset
    {
        get => _settings.LatencyPreset;
        set { _settings.LatencyPreset = value; OnPropertyChanged(); }
    }

    public uint CustomBufferFrames
    {
        get => _settings.CustomBufferFrames;
        set { _settings.CustomBufferFrames = value; OnPropertyChanged(); }
    }

    public bool AutoDetectDevices
    {
        get => _settings.AutoDetectDevices;
        set { _settings.AutoDetectDevices = value; OnPropertyChanged(); }
    }

    public bool AutostartWithWindows
    {
        get => _settings.AutostartWithWindows;
        set { _settings.AutostartWithWindows = value; OnPropertyChanged(); }
    }

    public bool MinimizeToTray
    {
        get => _settings.MinimizeToTray;
        set { _settings.MinimizeToTray = value; OnPropertyChanged(); }
    }

    public bool StartMinimized
    {
        get => _settings.StartMinimized;
        set { _settings.StartMinimized = value; OnPropertyChanged(); }
    }

    public AppSettings CurrentSettings => _settings;

    public void InitializeEngine()
    {
        try
        {
            _engineHandle = EngineNative.SmEngine_Create();
            RefreshDevices();
            SyncViewModelsFromSettings();
            StartOrApplyEngine();
            _telemetryTimer.Start();
        }
        catch (DllNotFoundException)
        {
            EngineStatusLabel = "ScamMixer.Engine.dll fehlt";
            LatencySummary = "Engine nicht geladen";
        }
        catch (Exception ex)
        {
            EngineStatusLabel = $"Engine-Fehler: {ex.Message}";
        }
    }

    public void RefreshDevices()
    {
        if (_engineHandle == nint.Zero) return;

        EngineNative.SmEngine_RefreshDevices(_engineHandle);
        var raw = new EngineNative.SmDeviceInfo[128];
        uint total = EngineNative.SmEngine_GetDevices(_engineHandle, raw, (uint)raw.Length);
        uint count = Math.Min(total, (uint)raw.Length);

        CaptureDevices.Clear();
        RenderDevices.Clear();

        CaptureDevices.Add(new AudioDeviceOption { Id = string.Empty, Name = "(Nicht zugewiesen)", Direction = EndpointDirection.Capture });
        RenderDevices.Add(new AudioDeviceOption { Id = string.Empty, Name = "(Nicht zugewiesen)", Direction = EndpointDirection.Render });

        for (uint i = 0; i < count; i++)
        {
            var d = raw[i];
            var opt = new AudioDeviceOption
            {
                Id = d.Id ?? string.Empty,
                Name = d.Name ?? "Unbekanntes Gerät",
                Direction = (EndpointDirection)d.Direction,
                BackendMode = (AudioBackendMode)d.BackendMode,
                DefaultSampleRate = d.DefaultSampleRate,
                Channels = d.Channels,
                IsDefault = d.IsDefault != 0,
                IsVirtualScamMixer = d.IsVirtualScamMixer != 0
            };

            // Hide internal virtual sink/capture endpoints from hardware dropdowns
            if (opt.IsVirtualScamMixer) continue;

            if (opt.Direction == EndpointDirection.Capture)
                CaptureDevices.Add(opt);
            else
                RenderDevices.Add(opt);
        }

        _lastDeviceChangeCounter = EngineNative.SmEngine_GetDeviceChangeCounter(_engineHandle);
        SyncViewModelsFromSettings();
    }

    private void SyncViewModelsFromSettings()
    {
        for (int i = 0; i < 4; i++)
        {
            var cfg = _settings.Inputs[i];
            var match = CaptureDevices.FirstOrDefault(d => d.Id == cfg.DeviceId) ?? CaptureDevices.FirstOrDefault();
            Inputs[i].LoadFromSettings(cfg, match);
        }

        for (int o = 0; o < 2; o++)
        {
            var cfg = _settings.Outputs[o];
            var match = RenderDevices.FirstOrDefault(d => d.Id == cfg.DeviceId);
            if (match is null && o == 0 && string.IsNullOrEmpty(cfg.DeviceId))
            {
                match = RenderDevices.FirstOrDefault(d => d.IsDefault) ?? RenderDevices.FirstOrDefault();
                if (match is not null && !string.IsNullOrEmpty(match.Id))
                {
                    cfg.DeviceId = match.Id;
                }
            }
            Outputs[o].LoadFromSettings(cfg, match ?? RenderDevices.FirstOrDefault());
        }
    }

    private void StartOrApplyEngine()
    {
        if (_engineHandle == nint.Zero) return;

        var nativeCfg = new EngineNative.SmEngineConfig
        {
            SampleRate = _settings.SampleRate,
            LatencyPreset = (uint)_settings.LatencyPreset,
            CustomBufferFrames = _settings.CustomBufferFrames,
            AutoDetectDevices = _settings.AutoDetectDevices ? 1u : 0u,
            Inputs = new EngineNative.SmInputConfig[EngineNative.MaxInputs],
            Outputs = new EngineNative.SmOutputConfig[EngineNative.MaxOutputs]
        };

        for (int i = 0; i < 4; i++)
        {
            nativeCfg.Inputs[i] = new EngineNative.SmInputConfig
            {
                DeviceId = _settings.Inputs[i].DeviceId ?? string.Empty,
                Enabled = _settings.Inputs[i].Enabled ? 1u : 0u,
                Muted = _settings.Inputs[i].Muted ? 1u : 0u,
                Solo = _settings.Inputs[i].Solo ? 1u : 0u,
                BackendMode = (uint)_settings.Inputs[i].BackendMode,
                GainDb = _settings.Inputs[i].GainDb
            };
        }

        for (int o = 0; o < 2; o++)
        {
            nativeCfg.Outputs[o] = new EngineNative.SmOutputConfig
            {
                DeviceId = _settings.Outputs[o].DeviceId ?? string.Empty,
                Enabled = _settings.Outputs[o].Enabled ? 1u : 0u,
                Muted = _settings.Outputs[o].Muted ? 1u : 0u,
                BackendMode = (uint)_settings.Outputs[o].BackendMode,
                GainDb = _settings.Outputs[o].GainDb
            };
        }

        EngineNative.SmEngine_Start(_engineHandle, ref nativeCfg);
    }

    private void PollTelemetry()
    {
        if (_engineHandle == nint.Zero) return;

        if (_settings.AutoDetectDevices)
        {
            ulong currCounter = EngineNative.SmEngine_GetDeviceChangeCounter(_engineHandle);
            if (currCounter != _lastDeviceChangeCounter)
            {
                RefreshDevices();
            }
        }

        if (_telemetryReader.TryRead(_engineHandle, out var snap))
        {
            EngineRunning = snap.EngineRunning != 0;
            _activeSampleRate = snap.MasterSampleRate;
            _activeBufferFrames = snap.ConfiguredBufferFrames;
            _cpuLoadPercent = snap.CpuLoadPercent;
            _xrunCount = snap.XrunCount;

            double mixerFrameMs = _activeSampleRate > 0
                ? (_activeBufferFrames * 1000.0 / _activeSampleRate)
                : 0.0;
            string presetName = ((LatencyPreset)snap.LatencyPreset) switch
            {
                LatencyPreset.UltraLow => "Ultra Low",
                LatencyPreset.Low => "Low",
                LatencyPreset.Balanced => "Balanced",
                LatencyPreset.Stable => "Stable",
                _ => "Custom"
            };

            LatencySummary = $"{presetName} • {_activeSampleRate / 1000.0:0.#} kHz • {_activeBufferFrames} smp ({mixerFrameMs:0.1} ms) • CPU {_cpuLoadPercent:0.1}%";
            EngineStatusLabel = EngineRunning
                ? (_xrunCount > 0 ? $"Aktiv (XRuns: {_xrunCount})" : "Echtzeit-Engine aktiv")
                : "Gestoppt";

            for (int i = 0; i < 4; i++)
                Inputs[i].UpdateTelemetry(in snap.Inputs[i]);
            for (int o = 0; o < 2; o++)
                Outputs[o].UpdateTelemetry(in snap.Outputs[o]);
        }
    }

    internal void OnChannelEnabledChanged(uint idx, bool enabled)
    {
        _settings.Inputs[(int)idx].Enabled = enabled;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputEnabled(_engineHandle, idx, enabled ? 1u : 0u);
        _settingsService.Save(_settings);
    }

    internal void OnChannelGainChanged(uint idx, float gainDb)
    {
        _settings.Inputs[(int)idx].GainDb = gainDb;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputGainDb(_engineHandle, idx, gainDb);
        _settingsService.Save(_settings);
    }

    internal void OnChannelMuteChanged(uint idx, bool muted)
    {
        _settings.Inputs[(int)idx].Muted = muted;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputMute(_engineHandle, idx, muted ? 1u : 0u);
        _settingsService.Save(_settings);
    }

    internal void OnChannelSoloChanged(uint idx, bool solo)
    {
        _settings.Inputs[(int)idx].Solo = solo;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputSolo(_engineHandle, idx, solo ? 1u : 0u);
        _settingsService.Save(_settings);
    }

    internal void OnChannelDeviceChanged(uint idx, AudioDeviceOption? opt)
    {
        _settings.Inputs[(int)idx].DeviceId = opt?.Id ?? string.Empty;
        if (opt is not null && opt.Id.StartsWith("ASIO::", StringComparison.Ordinal))
            _settings.Inputs[(int)idx].BackendMode = AudioBackendMode.Asio;
        _settingsService.Save(_settings);
        StartOrApplyEngine();
    }

    internal void OnChannelBackendChanged(uint idx, AudioBackendMode mode)
    {
        _settings.Inputs[(int)idx].BackendMode = mode;
        _settingsService.Save(_settings);
        StartOrApplyEngine();
    }

    internal void OnOutputEnabledChanged(uint idx, bool enabled)
    {
        _settings.Outputs[(int)idx].Enabled = enabled;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetOutputEnabled(_engineHandle, idx, enabled ? 1u : 0u);
        _settingsService.Save(_settings);
    }

    internal void OnOutputGainChanged(uint idx, float gainDb)
    {
        _settings.Outputs[(int)idx].GainDb = gainDb;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetOutputGainDb(_engineHandle, idx, gainDb);
        _settingsService.Save(_settings);
    }

    internal void OnOutputMuteChanged(uint idx, bool muted)
    {
        _settings.Outputs[(int)idx].Muted = muted;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetOutputMute(_engineHandle, idx, muted ? 1u : 0u);
        _settingsService.Save(_settings);
    }

    internal void OnOutputDeviceChanged(uint idx, AudioDeviceOption? opt)
    {
        _settings.Outputs[(int)idx].DeviceId = opt?.Id ?? string.Empty;
        if (opt is not null && opt.Id.StartsWith("ASIO::", StringComparison.Ordinal))
            _settings.Outputs[(int)idx].BackendMode = AudioBackendMode.Asio;
        _settingsService.Save(_settings);
        StartOrApplyEngine();
    }

    internal void OnOutputBackendChanged(uint idx, AudioBackendMode mode)
    {
        _settings.Outputs[(int)idx].BackendMode = mode;
        _settingsService.Save(_settings);
        StartOrApplyEngine();
    }

    private void SaveAndApplySettings()
    {
        AutostartService.SetEnabled(_settings.AutostartWithWindows, _settings.StartMinimized);
        _settingsService.Save(_settings);
        StartOrApplyEngine();
        IsSettingsOpen = false;
    }

    private void ResetToDefaults()
    {
        _settings = new AppSettings();
        AutostartService.SetEnabled(false, false);
        _settingsService.Save(_settings);
        SyncViewModelsFromSettings();
        StartOrApplyEngine();
        OnPropertyChanged(string.Empty);
    }

    private void RestartEngine()
    {
        RefreshDevices();
        StartOrApplyEngine();
    }

    public void Dispose()
    {
        _telemetryTimer.Stop();
        _settingsService.Save(_settings);
        _telemetryReader.Dispose();
        if (_engineHandle != nint.Zero)
        {
            EngineNative.SmEngine_Stop(_engineHandle);
            EngineNative.SmEngine_Destroy(_engineHandle);
            _engineHandle = nint.Zero;
        }
    }
}
