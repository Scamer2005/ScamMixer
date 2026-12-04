using System.Drawing;
using System.IO;
using System.Windows;
using Forms = System.Windows.Forms;

namespace ScamMixer.App.Services;

public sealed class TrayService : IDisposable
{
    private readonly Forms.NotifyIcon _notifyIcon;
    private readonly Icon? _ownedIcon;
    private readonly Window _mainWindow;
    private readonly Action _onExitRequested;

    public TrayService(Window mainWindow, Action onExitRequested)
    {
        _mainWindow = mainWindow;
        _onExitRequested = onExitRequested;

        var menu = new Forms.ContextMenuStrip();
        menu.Items.Add("ScamMixer öffnen", null, (_, _) => RestoreWindow());
        menu.Items.Add(new Forms.ToolStripSeparator());
        menu.Items.Add("Beenden", null, (_, _) => _onExitRequested());

        _ownedIcon = LoadAppIcon();

        _notifyIcon = new Forms.NotifyIcon
        {
            Icon = _ownedIcon ?? SystemIcons.Application,
            Text = "ScamMixer — Low-Latency Audio Mixer",
            ContextMenuStrip = menu,
            Visible = true
        };
        _notifyIcon.DoubleClick += (_, _) => RestoreWindow();
    }

    private static Icon? LoadAppIcon()
    {
        try
        {
            var resInfo = System.Windows.Application.GetResourceStream(
                new Uri("pack://application:,,,/Assets/ScamMixer.ico", UriKind.Absolute));
            if (resInfo?.Stream is not null)
            {
                using Stream stream = resInfo.Stream;
                return new Icon(stream);
            }
        }
        catch
        {
            // Fall through to executable icon extraction
        }

        try
        {
            string? exePath = Environment.ProcessPath;
            if (!string.IsNullOrEmpty(exePath))
            {
                return Icon.ExtractAssociatedIcon(exePath);
            }
        }
        catch
        {
            // Final fallback handled by caller
        }

        return null;
    }

    public void HideToTray()
    {
        _mainWindow.Hide();
    }

    public void RestoreWindow()
    {
        _mainWindow.Show();
        if (_mainWindow.WindowState == WindowState.Minimized)
        {
            _mainWindow.WindowState = WindowState.Normal;
        }
        _mainWindow.Activate();
    }

    public void Dispose()
    {
        _notifyIcon.Visible = false;
        _notifyIcon.Dispose();
        _ownedIcon?.Dispose();
    }
}
