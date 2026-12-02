using System.Windows;
using System.Windows.Media;
using Brush = System.Windows.Media.Brush;
using Color = System.Windows.Media.Color;
using Point = System.Windows.Point;

namespace ScamMixer.App.Controls;

public sealed class PeakMeter : FrameworkElement
{
    public static readonly DependencyProperty LeftLevelProperty =
        DependencyProperty.Register(nameof(LeftLevel), typeof(float), typeof(PeakMeter),
            new FrameworkPropertyMetadata(0.0f, FrameworkPropertyMetadataOptions.AffectsRender, OnLevelChanged));

    public static readonly DependencyProperty RightLevelProperty =
        DependencyProperty.Register(nameof(RightLevel), typeof(float), typeof(PeakMeter),
            new FrameworkPropertyMetadata(0.0f, FrameworkPropertyMetadataOptions.AffectsRender, OnLevelChanged));

    public static readonly DependencyProperty ClippedProperty =
        DependencyProperty.Register(nameof(Clipped), typeof(bool), typeof(PeakMeter),
            new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender));

    private double _holdL;
    private double _holdR;
    private DateTime _holdTimeL;
    private DateTime _holdTimeR;

    private static readonly Brush BgBrush = new SolidColorBrush(Color.FromRgb(0x0B, 0x0D, 0x11));
    private static readonly Brush PeakTickBrush = new SolidColorBrush(Color.FromRgb(0xE2, 0xE8, 0xF0));
    private static readonly Brush ClipBrush = new SolidColorBrush(Color.FromRgb(0xEF, 0x44, 0x44));
    private static readonly Brush MeterGradient = CreateMeterGradient();

    private static Brush CreateMeterGradient()
    {
        var g = new LinearGradientBrush
        {
            StartPoint = new Point(0, 1),
            EndPoint = new Point(0, 0)
        };
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0x10, 0xB9, 0x81), 0.0));  // Emerald (-60 dB)
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0x2D, 0xD4, 0xBF), 0.68)); // Teal (-18 dB)
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0xF5, 0x9E, 0x0B), 0.85)); // Amber (-6 dB)
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0xEF, 0x44, 0x44), 1.0));  // Crimson (0 dB)
        g.Freeze();
        return g;
    }

    public float LeftLevel
    {
        get => (float)GetValue(LeftLevelProperty);
        set => SetValue(LeftLevelProperty, value);
    }

    public float RightLevel
    {
        get => (float)GetValue(RightLevelProperty);
        set => SetValue(RightLevelProperty, value);
    }

    public bool Clipped
    {
        get => (bool)GetValue(ClippedProperty);
        set => SetValue(ClippedProperty, value);
    }

    private static void OnLevelChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is PeakMeter meter)
        {
            DateTime now = DateTime.UtcNow;
            double nl = LinearToNorm(meter.LeftLevel);
            double nr = LinearToNorm(meter.RightLevel);

            if (nl >= meter._holdL || (now - meter._holdTimeL).TotalMilliseconds > 1100)
            {
                meter._holdL = nl;
                meter._holdTimeL = now;
            }
            if (nr >= meter._holdR || (now - meter._holdTimeR).TotalMilliseconds > 1100)
            {
                meter._holdR = nr;
                meter._holdTimeR = now;
            }
        }
    }

    private static double LinearToNorm(float linear)
    {
        if (linear <= 1.0e-5f) return 0.0;
        double db = 20.0 * Math.Log10(linear);
        return Math.Clamp((db + 60.0) / 60.0, 0.0, 1.0);
    }

    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth;
        double h = ActualHeight;
        if (w <= 4 || h <= 16) return;

        const double clipLedH = 5.0;
        const double gap = 3.0;
        double barAreaY = clipLedH + gap;
        double barAreaH = Math.Max(4.0, h - barAreaY);
        double barW = Math.Max(3.0, (w - 3.0) * 0.5);

        // Clip LED bar at top
        var clipRect = new Rect(0, 0, w, clipLedH);
        dc.DrawRoundedRectangle(Clipped ? ClipBrush : new SolidColorBrush(Color.FromRgb(0x1E, 0x24, 0x30)), null, clipRect, 1.5, 1.5);

        // Left & Right background wells
        dc.DrawRoundedRectangle(BgBrush, null, new Rect(0, barAreaY, barW, barAreaH), 2, 2);
        dc.DrawRoundedRectangle(BgBrush, null, new Rect(barW + 3.0, barAreaY, barW, barAreaH), 2, 2);

        double normL = LinearToNorm(LeftLevel);
        double normR = LinearToNorm(RightLevel);

        if (normL > 0.005)
        {
            double fillH = normL * barAreaH;
            dc.DrawRoundedRectangle(MeterGradient, null, new Rect(0, barAreaY + barAreaH - fillH, barW, fillH), 1.5, 1.5);
        }
        if (normR > 0.005)
        {
            double fillH = normR * barAreaH;
            dc.DrawRoundedRectangle(MeterGradient, null, new Rect(barW + 3.0, barAreaY + barAreaH - fillH, barW, fillH), 1.5, 1.5);
        }

        // Peak-hold ticks
        if (_holdL > 0.02)
        {
            double hy = barAreaY + barAreaH - _holdL * barAreaH;
            dc.DrawRectangle(PeakTickBrush, null, new Rect(0, hy, barW, 1.5));
        }
        if (_holdR > 0.02)
        {
            double hy = barAreaY + barAreaH - _holdR * barAreaH;
            dc.DrawRectangle(PeakTickBrush, null, new Rect(barW + 3.0, hy, barW, 1.5));
        }
    }
}
