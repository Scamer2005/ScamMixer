using System.ComponentModel;
using System.Windows;
using ScamMixer.App.Services;
using ScamMixer.App.ViewModels;

namespace ScamMixer.App;

public partial class MainWindow : Window
{
    private readonly MixerViewModel _viewModel;
    private readonly TrayService _trayService;
    private bool _forceExit;

    public MainWindow(bool startMinimizedArg)
    {
        _viewModel = new MixerViewModel();
        InitializeComponent();
        DataContext = _viewModel;

        _trayService = new TrayService(this, ExitApplication);
        bool startMinimized = startMinimizedArg || _viewModel.StartMinimized;
        _viewModel.SetUiActive(!startMinimized);
        _viewModel.InitializeEngine();

        IsVisibleChanged += (_, _) => UpdateUiActiveState();

        if (startMinimized)
        {
            WindowState = WindowState.Minimized;
            if (_viewModel.MinimizeToTray)
            {
                Loaded += (_, _) => _trayService.HideToTray();
            }
        }
    }

    private void UpdateUiActiveState()
    {
        _viewModel.SetUiActive(IsVisible && WindowState != WindowState.Minimized);
    }

    protected override void OnKeyDown(System.Windows.Input.KeyEventArgs e)
    {
        if (e.Key == System.Windows.Input.Key.Escape && _viewModel.IsSettingsOpen)
        {
            _viewModel.IsSettingsOpen = false;
            e.Handled = true;
        }
        base.OnKeyDown(e);
    }

    protected override void OnStateChanged(EventArgs e)
    {
        base.OnStateChanged(e);
        if (WindowState == WindowState.Minimized && _viewModel.MinimizeToTray)
        {
            _trayService.HideToTray();
        }
        UpdateUiActiveState();
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        if (!_forceExit && _viewModel.MinimizeToTray)
        {
            e.Cancel = true;
            _trayService.HideToTray();
            UpdateUiActiveState();
            return;
        }
        base.OnClosing(e);
    }

    protected override void OnClosed(EventArgs e)
    {
        _trayService.Dispose();
        _viewModel.Dispose();
        base.OnClosed(e);
    }

    private void ExitApplication()
    {
        _forceExit = true;
        Close();
    }
}
