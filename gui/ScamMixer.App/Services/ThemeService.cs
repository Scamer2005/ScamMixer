using System.Windows;
using ScamMixer.App.Models;

namespace ScamMixer.App.Services;

public static class ThemeService
{
    private const string CraftAttackUri = "Styles/Themes/CraftAttackTheme.xaml";
    private const string StudioConsoleUri = "Styles/Themes/StudioConsoleTheme.xaml";

    public static void ApplyTheme(AppDesignTheme theme)
    {
        var app = System.Windows.Application.Current;
        if (app is null) return;

        string targetUriString = theme switch
        {
            AppDesignTheme.StudioConsole => StudioConsoleUri,
            _ => CraftAttackUri
        };

        var merged = app.Resources.MergedDictionaries;
        var nextDict = new ResourceDictionary
        {
            Source = new Uri(targetUriString, UriKind.Relative)
        };

        int existingIndex = -1;
        for (int i = 0; i < merged.Count; i++)
        {
            string? src = merged[i].Source?.OriginalString;
            if (src is not null && src.Contains("Styles/Themes/", StringComparison.OrdinalIgnoreCase))
            {
                existingIndex = i;
                break;
            }
        }

        if (existingIndex >= 0)
        {
            merged[existingIndex] = nextDict;
        }
        else
        {
            merged.Insert(0, nextDict);
        }
    }
}
