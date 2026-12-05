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

    protected bool SetProperty<T>(ref T field, T value, PropertyChangedEventArgs cachedArgs)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return false;
        field = value;
        PropertyChanged?.Invoke(this, cachedArgs);
        return true;
    }

    protected bool SetProperty<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return false;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
        return true;
    }

    protected void OnPropertyChanged(PropertyChangedEventArgs cachedArgs)
    {
        PropertyChanged?.Invoke(this, cachedArgs);
    }

    protected void OnPropertyChanged([CallerMemberName] string? name = null)
    {
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }
}

internal static class CachedPropArgs
{
    public static readonly PropertyChangedEventArgs PeakLeft = new(nameof(ChannelStripViewModel.PeakLeft));
    public static readonly PropertyChangedEventArgs PeakRight = new(nameof(ChannelStripViewModel.PeakRight));
    public static readonly PropertyChangedEventArgs Clipped = new(nameof(ChannelStripViewModel.Clipped));
    public static readonly PropertyChangedEventArgs ConnectionState = new(nameof(ChannelStripViewModel.ConnectionState));
    public static readonly PropertyChangedEventArgs IsConnected = new(nameof(ChannelStripViewModel.IsConnected));
    public static readonly PropertyChangedEventArgs GainDb = new(nameof(ChannelStripViewModel.GainDb));
    public static readonly PropertyChangedEventArgs GainDbFormatted = new(nameof(ChannelStripViewModel.GainDbFormatted));
    public static readonly PropertyChangedEventArgs IsEnabled = new(nameof(ChannelStripViewModel.IsEnabled));
    public static readonly PropertyChangedEventArgs IsMuted = new(nameof(ChannelStripViewModel.IsMuted));
    public static readonly PropertyChangedEventArgs IsSolo = new(nameof(ChannelStripViewModel.IsSolo));
    public static readonly PropertyChangedEventArgs RouteToHw = new(nameof(ChannelStripViewModel.RouteToHw));
    public static readonly PropertyChangedEventArgs RouteToVirtual = new(nameof(ChannelStripViewModel.RouteToVirtual));
    public static readonly PropertyChangedEventArgs SelectedDevice = new(nameof(ChannelStripViewModel.SelectedDevice));
    public static readonly PropertyChangedEventArgs BackendMode = new(nameof(ChannelStripViewModel.BackendMode));
    public static readonly PropertyChangedEventArgs All = new(string.Empty);
}

public sealed class ChannelStripViewModel : ObservableObject
{
    private readonly MixerViewModel _parent;
    private bool _isEnabled;
    private bool _isMuted;
    private bool _isSolo;
    private bool _routeToHw = true;
    private bool _routeToVirtual = true;
    private float _gainDb;
    private AudioDeviceOption? _selectedDevice;
    private AudioBackendMode _backendMode;
    private float _peakLeft;
    private float _peakRight;
    private bool _clipped;
    private DeviceConnectionState _connectionState;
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
        ToggleRouteHwCommand = new RelayCommand(() => RouteToHw = !RouteToHw);
        ToggleRouteVirtualCommand = new RelayCommand(() => RouteToVirtual = !RouteToVirtual);
    }

    public uint Index { get; }
    public string Title { get; }
    public bool IsHardware { get; }
    public bool IsVirtual => !IsHardware;
    public ObservableCollection<AudioDeviceOption> AvailableDevices => _parent.CaptureDevices;

    public RelayCommand ToggleEnabledCommand { get; }
    public RelayCommand ToggleMuteCommand { get; }
    public RelayCommand ToggleSoloCommand { get; }
    public RelayCommand ToggleRouteHwCommand { get; }
    public RelayCommand ToggleRouteVirtualCommand { get; }

    public bool IsEnabled
    {
        get => _isEnabled;
        set
        {
            if (SetProperty(ref _isEnabled, value, CachedPropArgs.IsEnabled))
            {
                OnPropertyChanged(CachedPropArgs.IsConnected);
                if (!_suppressCallbacks)
                    _parent.OnChannelEnabledChanged(Index, value);
            }
        }
    }

    public bool IsMuted
    {
        get => _isMuted;
        set
        {
            if (SetProperty(ref _isMuted, value, CachedPropArgs.IsMuted) && !_suppressCallbacks)
                _parent.OnChannelMuteChanged(Index, value);
        }
    }

    public bool IsSolo
    {
        get => _isSolo;
        set
        {
            if (SetProperty(ref _isSolo, value, CachedPropArgs.IsSolo) && !_suppressCallbacks)
                _parent.OnChannelSoloChanged(Index, value);
        }
    }

    public bool RouteToHw
    {
        get => _routeToHw;
        set
        {
            if (SetProperty(ref _routeToHw, value, CachedPropArgs.RouteToHw) && !_suppressCallbacks)
                _parent.OnChannelRoutingChanged(Index, 0, value);
        }
    }

    public bool RouteToVirtual
    {
        get => _routeToVirtual;
        set
        {
            if (SetProperty(ref _routeToVirtual, value, CachedPropArgs.RouteToVirtual) && !_suppressCallbacks)
                _parent.OnChannelRoutingChanged(Index, 1, value);
        }
    }

    public float GainDb
    {
        get => _gainDb;
        set
        {
            float clamped = Math.Clamp(value, -60.0f, 12.0f);
            if (SetProperty(ref _gainDb, clamped, CachedPropArgs.GainDb))
            {
                OnPropertyChanged(CachedPropArgs.GainDbFormatted);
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
            if (SetProperty(ref _selectedDevice, value, CachedPropArgs.SelectedDevice) && !_suppressCallbacks)
                _parent.OnChannelDeviceChanged(Index, value);
        }
    }

    public AudioBackendMode BackendMode
    {
        get => _backendMode;
        set
        {
            if (SetProperty(ref _backendMode, value, CachedPropArgs.BackendMode) && !_suppressCallbacks)
                _parent.OnChannelBackendChanged(Index, value);
        }
    }

    public float PeakLeft { get => _peakLeft; private set => SetProperty(ref _peakLeft, value, CachedPropArgs.PeakLeft); }
    public float PeakRight { get => _peakRight; private set => SetProperty(ref _peakRight, value, CachedPropArgs.PeakRight); }
    public bool Clipped { get => _clipped; private set => SetProperty(ref _clipped, value, CachedPropArgs.Clipped); }
    public bool IsConnected => _isEnabled && _connectionState == DeviceConnectionState.Connected;
    public bool HasPendingDecay => _peakLeft > 0.0f || _peakRight > 0.0f;

    public DeviceConnectionState ConnectionState
    {
        get => _connectionState;
        private set
        {
            if (SetProperty(ref _connectionState, value, CachedPropArgs.ConnectionState))
                OnPropertyChanged(CachedPropArgs.IsConnected);
        }
    }

    public void SyncEnabledWithoutRestart(bool enabled)
    {
        if (_isEnabled == enabled) return;
        _suppressCallbacks = true;
        _isEnabled = enabled;
        OnPropertyChanged(CachedPropArgs.IsEnabled);
        OnPropertyChanged(CachedPropArgs.IsConnected);
        _suppressCallbacks = false;
    }

    public void LoadFromSettings(ChannelSettings cfg, AudioDeviceOption? matchedDevice)
    {
        _suppressCallbacks = true;
        _isEnabled = cfg.Enabled;
        _isMuted = cfg.Muted;
        _isSolo = cfg.Solo;
        _routeToHw = cfg.RouteToHw;
        _routeToVirtual = cfg.RouteToVirtual;
        _gainDb = cfg.GainDb;
        _backendMode = cfg.BackendMode;
        _selectedDevice = matchedDevice;
        OnPropertyChanged(CachedPropArgs.All);
        _suppressCallbacks = false;
    }

    public void UpdateTelemetry(in EngineNative.SmChannelTelemetry t)
    {
        ApplyPeakTargets(
            t.PeakLeft < 1.0e-4f ? 0.0f : t.PeakLeft,
            t.PeakRight < 1.0e-4f ? 0.0f : t.PeakRight);

        if (_clipped != (t.Clipped != 0))
            Clipped = t.Clipped != 0;
        if (_connectionState != (DeviceConnectionState)t.ConnectionState)
            ConnectionState = (DeviceConnectionState)t.ConnectionState;
    }

    public void StepDecay()
    {
        if (HasPendingDecay)
        {
            ApplyPeakTargets(0.0f, 0.0f);
        }
    }

    private void ApplyPeakTargets(float targetL, float targetR)
    {
        float nextL = _peakLeft * 0.45f + targetL * 0.55f;
        float nextR = _peakRight * 0.45f + targetR * 0.55f;
        if (nextL < 1.0e-4f) nextL = 0.0f;
        if (nextR < 1.0e-4f) nextR = 0.0f;

        if ((nextL == 0.0f && _peakLeft != 0.0f) || MathF.Abs(nextL - _peakLeft) > 0.002f)
            PeakLeft = nextL;
        else
            _peakLeft = nextL;

        if ((nextR == 0.0f && _peakRight != 0.0f) || MathF.Abs(nextR - _peakRight) > 0.002f)
            PeakRight = nextR;
        else
            _peakRight = nextR;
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
    private bool _suppressCallbacks;

    public OutputStripViewModel(MixerViewModel parent, uint index, string busBadge, string title, bool isHardware)
    {
        _parent = parent;
        Index = index;
        BusBadge = busBadge;
        Title = title;
        IsHardware = isHardware;
        ToggleEnabledCommand = new RelayCommand(() => IsEnabled = !IsEnabled);
        ToggleMuteCommand = new RelayCommand(() => IsMuted = !IsMuted);
    }

    public uint Index { get; }
    public string BusBadge { get; }
    public string Title { get; }
    public bool IsHardware { get; }
    public bool IsVirtual => !IsHardware;
    public string BusRoleHint => IsHardware ? "A1 • DIREKT-AUSGANG" : "B1 • VIRTUELLER BUS";
    public ObservableCollection<AudioDeviceOption> AvailableDevices => _parent.RenderDevices;

    public RelayCommand ToggleEnabledCommand { get; }
    public RelayCommand ToggleMuteCommand { get; }

    public bool IsEnabled
    {
        get => _isEnabled;
        set
        {
            if (SetProperty(ref _isEnabled, value, CachedPropArgs.IsEnabled))
            {
                OnPropertyChanged(CachedPropArgs.IsConnected);
                if (!_suppressCallbacks)
                    _parent.OnOutputEnabledChanged(Index, value);
            }
        }
    }

    public bool IsMuted
    {
        get => _isMuted;
        set
        {
            if (SetProperty(ref _isMuted, value, CachedPropArgs.IsMuted) && !_suppressCallbacks)
                _parent.OnOutputMuteChanged(Index, value);
        }
    }

    public float GainDb
    {
        get => _gainDb;
        set
        {
            float clamped = Math.Clamp(value, -60.0f, 12.0f);
            if (SetProperty(ref _gainDb, clamped, CachedPropArgs.GainDb))
            {
                OnPropertyChanged(CachedPropArgs.GainDbFormatted);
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
            if (SetProperty(ref _selectedDevice, value, CachedPropArgs.SelectedDevice) && !_suppressCallbacks)
                _parent.OnOutputDeviceChanged(Index, value);
        }
    }

    public AudioBackendMode BackendMode
    {
        get => _backendMode;
        set
        {
            if (SetProperty(ref _backendMode, value, CachedPropArgs.BackendMode) && !_suppressCallbacks)
                _parent.OnOutputBackendChanged(Index, value);
        }
    }

    public float PeakLeft { get => _peakLeft; private set => SetProperty(ref _peakLeft, value, CachedPropArgs.PeakLeft); }
    public float PeakRight { get => _peakRight; private set => SetProperty(ref _peakRight, value, CachedPropArgs.PeakRight); }
    public bool Clipped { get => _clipped; private set => SetProperty(ref _clipped, value, CachedPropArgs.Clipped); }
    public bool IsConnected => _isEnabled && _connectionState == DeviceConnectionState.Connected;
    public bool HasPendingDecay => _peakLeft > 0.0f || _peakRight > 0.0f;

    public DeviceConnectionState ConnectionState
    {
        get => _connectionState;
        private set
        {
            if (SetProperty(ref _connectionState, value, CachedPropArgs.ConnectionState))
                OnPropertyChanged(CachedPropArgs.IsConnected);
        }
    }

    public void SyncEnabledWithoutRestart(bool enabled)
    {
        if (_isEnabled == enabled) return;
        _suppressCallbacks = true;
        _isEnabled = enabled;
        OnPropertyChanged(CachedPropArgs.IsEnabled);
        OnPropertyChanged(CachedPropArgs.IsConnected);
        _suppressCallbacks = false;
    }

    public void LoadFromSettings(OutputSettings cfg, AudioDeviceOption? matchedDevice)
    {
        _suppressCallbacks = true;
        _isEnabled = cfg.Enabled;
        _isMuted = cfg.Muted;
        _gainDb = cfg.GainDb;
        _backendMode = cfg.BackendMode;
        _selectedDevice = matchedDevice;
        OnPropertyChanged(CachedPropArgs.All);
        _suppressCallbacks = false;
    }

    public void UpdateTelemetry(in EngineNative.SmChannelTelemetry t)
    {
        ApplyPeakTargets(
            t.PeakLeft < 1.0e-4f ? 0.0f : t.PeakLeft,
            t.PeakRight < 1.0e-4f ? 0.0f : t.PeakRight);

        if (_clipped != (t.Clipped != 0))
            Clipped = t.Clipped != 0;
        if (_connectionState != (DeviceConnectionState)t.ConnectionState)
            ConnectionState = (DeviceConnectionState)t.ConnectionState;
    }

    public void StepDecay()
    {
        if (HasPendingDecay)
        {
            ApplyPeakTargets(0.0f, 0.0f);
        }
    }

    private void ApplyPeakTargets(float targetL, float targetR)
    {
        float nextL = _peakLeft * 0.45f + targetL * 0.55f;
        float nextR = _peakRight * 0.45f + targetR * 0.55f;
        if (nextL < 1.0e-4f) nextL = 0.0f;
        if (nextR < 1.0e-4f) nextR = 0.0f;

        if ((nextL == 0.0f && _peakLeft != 0.0f) || MathF.Abs(nextL - _peakLeft) > 0.002f)
            PeakLeft = nextL;
        else
            _peakLeft = nextL;

        if ((nextR == 0.0f && _peakRight != 0.0f) || MathF.Abs(nextR - _peakRight) > 0.002f)
            PeakRight = nextR;
        else
            _peakRight = nextR;
    }
}

public sealed class MixerViewModel : ObservableObject, IDisposable
{
    private readonly SettingsService _settingsService = new();
    private readonly TelemetryReader _telemetryReader = new();
    private readonly DispatcherTimer _telemetryTimer;
    private readonly DispatcherTimer _saveDebounceTimer;
    private nint _engineHandle;
    private ulong _lastDeviceChangeCounter;
    private bool _isRefreshingDevices;
    private bool _isUiActive = true;
    private bool _savePending;

    private AppSettings _settings;
    private bool _isSettingsOpen;

    public MixerViewModel()
    {
        _settings = _settingsService.Load();
        ThemeService.ApplyTheme(_settings.DesignTheme);

        Inputs =
        [
            new ChannelStripViewModel(this, 0, "HARDWARE IN 1", true),
            new ChannelStripViewModel(this, 1, "HARDWARE IN 2", true),
            new ChannelStripViewModel(this, 2, "HARDWARE IN 3", true),
            new ChannelStripViewModel(this, 3, "SCAMMIXER INPUT", false)
        ];

        Outputs =
        [
            new OutputStripViewModel(this, 0, "A1", "HARDWARE OUT", true),
            new OutputStripViewModel(this, 1, "B1", "SCAMMIXER OUT", false)
        ];

        OpenSettingsCommand = new RelayCommand(() => IsSettingsOpen = true);
        CloseSettingsCommand = new RelayCommand(() => IsSettingsOpen = false);
        SaveSettingsCommand = new RelayCommand(SaveAndApplySettings);
        ResetDefaultsCommand = new RelayCommand(ResetToDefaults);
        RefreshDevicesCommand = new RelayCommand(RefreshDevices);
        RestartEngineCommand = new RelayCommand(RestartEngine);

        _saveDebounceTimer = new DispatcherTimer(DispatcherPriority.Background)
        {
            Interval = TimeSpan.FromMilliseconds(350)
        };
        _saveDebounceTimer.Tick += (_, _) => FlushSave();

        _telemetryTimer = new DispatcherTimer(DispatcherPriority.Normal)
        {
            Interval = TimeSpan.FromMilliseconds(33) // ~30 Hz when visible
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

    public AppDesignTheme SelectedDesignTheme
    {
        get => _settings.DesignTheme;
        set
        {
            if (_settings.DesignTheme != value)
            {
                _settings.DesignTheme = value;
                ThemeService.ApplyTheme(value);
                _settingsService.Save(_settings);
                OnPropertyChanged();
            }
        }
    }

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

    public void SetUiActive(bool active)
    {
        if (_isUiActive == active) return;
        _isUiActive = active;

        if (_engineHandle == nint.Zero) return;

        if (active)
        {
            _telemetryTimer.Interval = TimeSpan.FromMilliseconds(33);
            _telemetryTimer.Start();
            PollTelemetry();
        }
        else if (_settings.AutoDetectDevices)
        {
            // Keep lightweight 1 Hz hot-plug polling only while minimized/in tray
            _telemetryTimer.Interval = TimeSpan.FromMilliseconds(1000);
            _telemetryTimer.Start();
        }
        else
        {
            _telemetryTimer.Stop();
        }
    }

    public void InitializeEngine()
    {
        try
        {
            _engineHandle = EngineNative.SmEngine_Create();
            RefreshDevices();
            SyncViewModelsFromSettings();
            StartOrApplyEngine();

            if (_isUiActive)
            {
                _telemetryTimer.Interval = TimeSpan.FromMilliseconds(33);
                _telemetryTimer.Start();
            }
            else if (_settings.AutoDetectDevices)
            {
                _telemetryTimer.Interval = TimeSpan.FromMilliseconds(1000);
                _telemetryTimer.Start();
            }
        }
        catch (DllNotFoundException)
        {
            // Engine DLL absent in non-deployed debug environments
        }
        catch (Exception)
        {
            // Keep UI interactive even if backend init fails
        }
    }

    public void RefreshDevices()
    {
        if (_engineHandle == nint.Zero) return;

        _isRefreshingDevices = true;
        try
        {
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

                if (opt.IsVirtualScamMixer) continue;

                if (opt.Direction == EndpointDirection.Capture)
                    CaptureDevices.Add(opt);
                else
                    RenderDevices.Add(opt);
            }

            _lastDeviceChangeCounter = EngineNative.SmEngine_GetDeviceChangeCounter(_engineHandle);
            SyncViewModelsFromSettings();
        }
        finally
        {
            _isRefreshingDevices = false;
        }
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
                GainDb = _settings.Inputs[i].GainDb,
                RouteToHw = _settings.Inputs[i].RouteToHw ? 1u : 0u,
                RouteToVirtual = _settings.Inputs[i].RouteToVirtual ? 1u : 0u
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

        if (!_isUiActive) return;

        if (_telemetryReader.TryRead(_engineHandle, out var snap))
        {
            for (int i = 0; i < 4; i++)
            {
                var ch = snap.GetInput(i);
                Inputs[i].UpdateTelemetry(in ch);
            }
            for (int o = 0; o < 2; o++)
            {
                var ch = snap.GetOutput(o);
                Outputs[o].UpdateTelemetry(in ch);
            }
        }
        else
        {
            for (int i = 0; i < 4; i++)
            {
                if (Inputs[i].HasPendingDecay)
                    Inputs[i].StepDecay();
            }
            for (int o = 0; o < 2; o++)
            {
                if (Outputs[o].HasPendingDecay)
                    Outputs[o].StepDecay();
            }
        }
    }

    private void ScheduleSave()
    {
        _savePending = true;
        _saveDebounceTimer.Stop();
        _saveDebounceTimer.Start();
    }

    private void FlushSave()
    {
        _saveDebounceTimer.Stop();
        if (_savePending)
        {
            _savePending = false;
            _settingsService.Save(_settings);
        }
    }

    internal void OnChannelEnabledChanged(uint idx, bool enabled)
    {
        _settings.Inputs[(int)idx].Enabled = enabled;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputEnabled(_engineHandle, idx, enabled ? 1u : 0u);
        ScheduleSave();
    }

    internal void OnChannelGainChanged(uint idx, float gainDb)
    {
        _settings.Inputs[(int)idx].GainDb = gainDb;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputGainDb(_engineHandle, idx, gainDb);
        ScheduleSave();
    }

    internal void OnChannelMuteChanged(uint idx, bool muted)
    {
        _settings.Inputs[(int)idx].Muted = muted;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputMute(_engineHandle, idx, muted ? 1u : 0u);
        ScheduleSave();
    }

    internal void OnChannelSoloChanged(uint idx, bool solo)
    {
        _settings.Inputs[(int)idx].Solo = solo;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputSolo(_engineHandle, idx, solo ? 1u : 0u);
        ScheduleSave();
    }

    internal void OnChannelRoutingChanged(uint idx, uint outputIdx, bool enabled)
    {
        if (outputIdx == 0)
            _settings.Inputs[(int)idx].RouteToHw = enabled;
        else
            _settings.Inputs[(int)idx].RouteToVirtual = enabled;

        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetInputRouting(_engineHandle, idx, outputIdx, enabled ? 1u : 0u);
        ScheduleSave();
    }

    internal void OnChannelDeviceChanged(uint idx, AudioDeviceOption? opt)
    {
        if (_isRefreshingDevices) return;

        string newId = opt?.Id ?? string.Empty;
        if (string.Equals(_settings.Inputs[(int)idx].DeviceId, newId, StringComparison.Ordinal))
            return;

        _settings.Inputs[(int)idx].DeviceId = newId;
        if (!string.IsNullOrEmpty(newId) && !_settings.Inputs[(int)idx].Enabled)
        {
            _settings.Inputs[(int)idx].Enabled = true;
            Inputs[(int)idx].SyncEnabledWithoutRestart(true);
        }

        if (opt is not null)
        {
            if (opt.Id.StartsWith("ASIO::", StringComparison.Ordinal))
                _settings.Inputs[(int)idx].BackendMode = AudioBackendMode.Asio;
            else if (_settings.Inputs[(int)idx].BackendMode == AudioBackendMode.Asio)
                _settings.Inputs[(int)idx].BackendMode = AudioBackendMode.WasapiShared;
        }
        _savePending = true;
        FlushSave();
        StartOrApplyEngine();
    }

    internal void OnChannelBackendChanged(uint idx, AudioBackendMode mode)
    {
        if (_isRefreshingDevices) return;
        _settings.Inputs[(int)idx].BackendMode = mode;
        _savePending = true;
        FlushSave();
        StartOrApplyEngine();
    }

    internal void OnOutputEnabledChanged(uint idx, bool enabled)
    {
        _settings.Outputs[(int)idx].Enabled = enabled;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetOutputEnabled(_engineHandle, idx, enabled ? 1u : 0u);
        ScheduleSave();
    }

    internal void OnOutputGainChanged(uint idx, float gainDb)
    {
        _settings.Outputs[(int)idx].GainDb = gainDb;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetOutputGainDb(_engineHandle, idx, gainDb);
        ScheduleSave();
    }

    internal void OnOutputMuteChanged(uint idx, bool muted)
    {
        _settings.Outputs[(int)idx].Muted = muted;
        if (_engineHandle != nint.Zero)
            EngineNative.SmEngine_SetOutputMute(_engineHandle, idx, muted ? 1u : 0u);
        ScheduleSave();
    }

    internal void OnOutputDeviceChanged(uint idx, AudioDeviceOption? opt)
    {
        if (_isRefreshingDevices) return;

        string newId = opt?.Id ?? string.Empty;
        if (string.Equals(_settings.Outputs[(int)idx].DeviceId, newId, StringComparison.Ordinal))
            return;

        _settings.Outputs[(int)idx].DeviceId = newId;
        if (!string.IsNullOrEmpty(newId) && !_settings.Outputs[(int)idx].Enabled)
        {
            _settings.Outputs[(int)idx].Enabled = true;
            Outputs[(int)idx].SyncEnabledWithoutRestart(true);
        }

        if (opt is not null)
        {
            if (opt.Id.StartsWith("ASIO::", StringComparison.Ordinal))
                _settings.Outputs[(int)idx].BackendMode = AudioBackendMode.Asio;
            else if (_settings.Outputs[(int)idx].BackendMode == AudioBackendMode.Asio)
                _settings.Outputs[(int)idx].BackendMode = AudioBackendMode.WasapiShared;
        }
        _savePending = true;
        FlushSave();
        StartOrApplyEngine();
    }

    internal void OnOutputBackendChanged(uint idx, AudioBackendMode mode)
    {
        if (_isRefreshingDevices) return;
        _settings.Outputs[(int)idx].BackendMode = mode;
        _savePending = true;
        FlushSave();
        StartOrApplyEngine();
    }

    private void SaveAndApplySettings()
    {
        AutostartService.SetEnabled(_settings.AutostartWithWindows, _settings.StartMinimized);
        _savePending = true;
        FlushSave();
        StartOrApplyEngine();
        IsSettingsOpen = false;
    }

    private void ResetToDefaults()
    {
        _settings = new AppSettings();
        ThemeService.ApplyTheme(_settings.DesignTheme);
        AutostartService.SetEnabled(false, false);
        _savePending = true;
        FlushSave();
        SyncViewModelsFromSettings();
        StartOrApplyEngine();
        OnPropertyChanged(CachedPropArgs.All);
    }

    private void RestartEngine()
    {
        RefreshDevices();
        StartOrApplyEngine();
    }

    public void Dispose()
    {
        _telemetryTimer.Stop();
        _saveDebounceTimer.Stop();
        _savePending = true;
        FlushSave();
        _telemetryReader.Dispose();
        if (_engineHandle != nint.Zero)
        {
            EngineNative.SmEngine_Stop(_engineHandle);
            EngineNative.SmEngine_Destroy(_engineHandle);
            _engineHandle = nint.Zero;
        }
    }
}
