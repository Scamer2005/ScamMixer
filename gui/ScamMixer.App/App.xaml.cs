using System.Windows;
using System.Windows.Media.Animation;

namespace ScamMixer.App;

public partial class App : System.Windows.Application
{
    private Mutex? _singleInstanceMutex;

    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        Timeline.DesiredFrameRateProperty.OverrideMetadata(
            typeof(Timeline),
            new FrameworkPropertyMetadata { DefaultValue = 30 });

        _singleInstanceMutex = new Mutex(true, @"Local\ScamMixerSingleInstanceMutex", out bool createdNew);
        if (!createdNew)
        {
            System.Windows.MessageBox.Show(
                "ScamMixer läuft bereits (prüfe ggf. das System-Tray-Symbol).",
                "ScamMixer",
                MessageBoxButton.OK,
                MessageBoxImage.Information);
            Shutdown();
            return;
        }

        bool startMinimized = e.Args.Any(a => string.Equals(a, "--minimized", StringComparison.OrdinalIgnoreCase));
        var mainWindow = new MainWindow(startMinimized);
        MainWindow = mainWindow;
        mainWindow.Show();
    }

    protected override void OnExit(ExitEventArgs e)
    {
        _singleInstanceMutex?.ReleaseMutex();
        _singleInstanceMutex?.Dispose();
        base.OnExit(e);
    }
}
