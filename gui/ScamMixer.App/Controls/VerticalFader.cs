using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using Brush = System.Windows.Media.Brush;
using Color = System.Windows.Media.Color;
using FontFamily = System.Windows.Media.FontFamily;
using MouseEventArgs = System.Windows.Input.MouseEventArgs;
using Pen = System.Windows.Media.Pen;
using Point = System.Windows.Point;
using SolidColorBrush = System.Windows.Media.SolidColorBrush;

namespace ScamMixer.App.Controls;

public sealed class VerticalFader : FrameworkElement
{
    public static readonly DependencyProperty ValueProperty =
        DependencyProperty.Register(
            nameof(Value),
            typeof(double),
            typeof(VerticalFader),
            new FrameworkPropertyMetadata(0.0, FrameworkPropertyMetadataOptions.BindsTwoWayByDefault | FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty MinimumProperty =
        DependencyProperty.Register(nameof(Minimum), typeof(double), typeof(VerticalFader),
            new FrameworkPropertyMetadata(-60.0, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty MaximumProperty =
        DependencyProperty.Register(nameof(Maximum), typeof(double), typeof(VerticalFader),
            new FrameworkPropertyMetadata(12.0, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty AccentBrushProperty =
        DependencyProperty.Register(nameof(AccentBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x22, 0xC5, 0x5E)), FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty SlotBrushProperty =
        DependencyProperty.Register(nameof(SlotBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x07, 0x08, 0x0C)), FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty SlotBorderBrushProperty =
        DependencyProperty.Register(nameof(SlotBorderBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x27, 0x2D, 0x40)), FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty TickBrushProperty =
        DependencyProperty.Register(nameof(TickBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x3C, 0x45, 0x5E)), FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty ZeroTickBrushProperty =
        DependencyProperty.Register(nameof(ZeroTickBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x94, 0xA3, 0xB8)), FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty LabelBrushProperty =
        DependencyProperty.Register(nameof(LabelBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x94, 0xA3, 0xB8)), FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty CapBorderBrushProperty =
        DependencyProperty.Register(nameof(CapBorderBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x5A, 0x66, 0x85)), FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty CapSurfaceBrushProperty =
        DependencyProperty.Register(nameof(CapSurfaceBrush), typeof(Brush), typeof(VerticalFader),
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x28, 0x2F, 0x42)), FrameworkPropertyMetadataOptions.AffectsRender));

    private bool _isDragging;

    static VerticalFader()
    {
        FocusableProperty.OverrideMetadata(typeof(VerticalFader), new FrameworkPropertyMetadata(true));
    }

    public VerticalFader()
    {
        SetResourceReference(SlotBrushProperty, "BgWellBrush");
        SetResourceReference(SlotBorderBrushProperty, "BorderSubtleBrush");
        SetResourceReference(TickBrushProperty, "FaderTickBrush");
        SetResourceReference(ZeroTickBrushProperty, "FaderZeroTickBrush");
        SetResourceReference(LabelBrushProperty, "FaderLabelBrush");
        SetResourceReference(CapBorderBrushProperty, "FaderCapBorderBrush");
        SetResourceReference(CapSurfaceBrushProperty, "FaderCapSurfaceBrush");
        Cursor = System.Windows.Input.Cursors.SizeNS;
    }

    public double Value
    {
        get => (double)GetValue(ValueProperty);
        set => SetValue(ValueProperty, Math.Clamp(value, Minimum, Maximum));
    }

    public double Minimum
    {
        get => (double)GetValue(MinimumProperty);
        set => SetValue(MinimumProperty, value);
    }

    public double Maximum
    {
        get => (double)GetValue(MaximumProperty);
        set => SetValue(MaximumProperty, value);
    }

    public Brush AccentBrush
    {
        get => (Brush)GetValue(AccentBrushProperty);
        set => SetValue(AccentBrushProperty, value);
    }

    public Brush SlotBrush
    {
        get => (Brush)GetValue(SlotBrushProperty);
        set => SetValue(SlotBrushProperty, value);
    }

    public Brush SlotBorderBrush
    {
        get => (Brush)GetValue(SlotBorderBrushProperty);
        set => SetValue(SlotBorderBrushProperty, value);
    }

    public Brush TickBrush
    {
        get => (Brush)GetValue(TickBrushProperty);
        set => SetValue(TickBrushProperty, value);
    }

    public Brush ZeroTickBrush
    {
        get => (Brush)GetValue(ZeroTickBrushProperty);
        set => SetValue(ZeroTickBrushProperty, value);
    }

    public Brush LabelBrush
    {
        get => (Brush)GetValue(LabelBrushProperty);
        set => SetValue(LabelBrushProperty, value);
    }

    public Brush CapBorderBrush
    {
        get => (Brush)GetValue(CapBorderBrushProperty);
        set => SetValue(CapBorderBrushProperty, value);
    }

    public Brush CapSurfaceBrush
    {
        get => (Brush)GetValue(CapSurfaceBrushProperty);
        set => SetValue(CapSurfaceBrushProperty, value);
    }

    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth;
        double h = ActualHeight;
        if (w <= 20 || h <= 36) return;

        const double padY = 14.0;
        double trackHeight = h - padY * 2;
        double trackX = Math.Max(34.0, w * 0.57);

        // Hardware dB scale ticks (dual-side console markings + 0 dB highlight)
        double[] majorTicks = [12, 6, 0, -6, -12, -24, -40, -60];
        double[] minorTicks = [9, 3, -3, -9, -18, -32, -50];

        var tickPen = new Pen(TickBrush, 1.0);
        var zeroPen = new Pen(ZeroTickBrush, 1.5);
        var typeface = new Typeface(new FontFamily("Consolas"), FontStyles.Normal, FontWeights.Medium, FontStretches.Normal);
        var boldTypeface = new Typeface(new FontFamily("Consolas"), FontStyles.Normal, FontWeights.Bold, FontStretches.Normal);
        double dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;

        foreach (double db in minorTicks)
        {
            double norm = (db - Minimum) / (Maximum - Minimum);
            double y = Math.Round(padY + (1.0 - norm) * trackHeight) + 0.5;
            dc.DrawLine(tickPen, new Point(trackX - 11, y), new Point(trackX - 7, y));
            dc.DrawLine(tickPen, new Point(trackX + 7, y), new Point(trackX + 11, y));
        }

        foreach (double db in majorTicks)
        {
            double norm = (db - Minimum) / (Maximum - Minimum);
            double y = Math.Round(padY + (1.0 - norm) * trackHeight) + 0.5;
            bool isZero = Math.Abs(db) < 0.01;

            Pen linePen = isZero ? zeroPen : tickPen;
            double len = isZero ? 17 : 14;
            dc.DrawLine(linePen, new Point(trackX - len, y), new Point(trackX - 7, y));
            dc.DrawLine(linePen, new Point(trackX + 7, y), new Point(trackX + len, y));

            string txt = db <= -60 ? "-∞" : (db > 0 ? $"+{db:0}" : $"{db:0}");
            var ft = new FormattedText(
                txt,
                CultureInfo.InvariantCulture,
                FlowDirection.RightToLeft,
                isZero ? boldTypeface : typeface,
                isZero ? 10.0 : 9.2,
                isZero ? ZeroTickBrush : LabelBrush,
                dpi);
            dc.DrawText(ft, new Point(trackX - 20, y - ft.Height * 0.5));
        }

        // Recessed console fader housing + center mechanical slit
        var housingRect = new Rect(trackX - 5.5, padY - 2, 11, trackHeight + 4);
        dc.DrawRoundedRectangle(SlotBrush, new Pen(SlotBorderBrush, 1.0), housingRect, 3.5, 3.5);

        // Deep inner shadow groove
        var innerSlit = new Rect(trackX - 1.5, padY + 1, 3, trackHeight - 2);
        dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromRgb(0x03, 0x04, 0x06)), null, innerSlit, 1.5, 1.5);

        // Active theme-colored LED travel strip from bottom up to fader cap
        double normVal = Math.Clamp((Value - Minimum) / (Maximum - Minimum), 0.0, 1.0);
        double thumbY = padY + (1.0 - normVal) * trackHeight;
        double fillHeight = (padY + trackHeight) - thumbY;
        if (fillHeight > 1.5)
        {
            Color accentColor = (AccentBrush as SolidColorBrush)?.Color ?? Color.FromRgb(0x22, 0xC5, 0x5E);
            var glowBrush = new SolidColorBrush(Color.FromArgb(0x42, accentColor.R, accentColor.G, accentColor.B));
            dc.DrawRoundedRectangle(glowBrush, null, new Rect(trackX - 3.5, thumbY, 7, fillHeight), 2.5, 2.5);
            dc.DrawRoundedRectangle(AccentBrush, null, new Rect(trackX - 1.5, thumbY, 3, fillHeight), 1.5, 1.5);
        }

        // Machined 3D concave console fader cap
        const double capW = 38.0;
        const double capH = 22.0;
        double capLeft = trackX - capW * 0.5;
        double capTop = thumbY - capH * 0.5;
        var capRect = new Rect(capLeft, capTop, capW, capH);

        // Drop shadow beneath cap
        var shadowRect = new Rect(capLeft + 1, capTop + 2.5, capW, capH);
        dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromArgb(0x90, 0x00, 0x00, 0x00)), null, shadowRect, 3.5, 3.5);

        // Concave metallic body gradient
        Color baseColor = (CapSurfaceBrush as SolidColorBrush)?.Color ?? Color.FromRgb(0x28, 0x2F, 0x42);
        Color hi = Lighten(baseColor, 26);
        Color midDark = Darken(baseColor, 18);
        Color bottomHi = Lighten(baseColor, 12);

        var capBody = new LinearGradientBrush(
            new GradientStopCollection
            {
                new GradientStop(hi, 0.0),
                new GradientStop(baseColor, 0.25),
                new GradientStop(midDark, 0.50),
                new GradientStop(baseColor, 0.78),
                new GradientStop(bottomHi, 1.0)
            },
            new Point(0, 0),
            new Point(0, 1));

        dc.DrawRoundedRectangle(capBody, new Pen(CapBorderBrush, 1.1), capRect, 3.5, 3.5);

        // Tactile grip grooves above and below center line
        var grooveDark = new Pen(new SolidColorBrush(Color.FromArgb(0x66, 0x00, 0x00, 0x00)), 1.0);
        var grooveLight = new Pen(new SolidColorBrush(Color.FromArgb(0x28, 0xFF, 0xFF, 0xFF)), 0.8);
        double[] grooveOffsets = [-6.5, -4.0, 4.0, 6.5];
        foreach (double offset in grooveOffsets)
        {
            double gy = Math.Round(thumbY + offset) + 0.5;
            dc.DrawLine(grooveDark, new Point(capLeft + 5, gy), new Point(capLeft + capW - 5, gy));
            dc.DrawLine(grooveLight, new Point(capLeft + 5, gy + 0.8), new Point(capLeft + capW - 5, gy + 0.8));
        }

        // High-contrast glowing center hairline
        dc.DrawLine(new Pen(AccentBrush, 2.4), new Point(capLeft + 3, thumbY), new Point(capLeft + capW - 3, thumbY));
        dc.DrawLine(new Pen(new SolidColorBrush(Color.FromArgb(0xCC, 0xFF, 0xFF, 0xFF)), 0.8), new Point(capLeft + 6, thumbY), new Point(capLeft + capW - 6, thumbY));
    }

    private static Color Lighten(Color c, byte amount) => Color.FromRgb(
        (byte)Math.Min(255, c.R + amount),
        (byte)Math.Min(255, c.G + amount),
        (byte)Math.Min(255, c.B + amount));

    private static Color Darken(Color c, byte amount) => Color.FromRgb(
        (byte)Math.Max(0, c.R - amount),
        (byte)Math.Max(0, c.G - amount),
        (byte)Math.Max(0, c.B - amount));

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        Focus();
        if (e.ClickCount == 2)
        {
            Value = 0.0; // Double-click snaps to unity 0.0 dB
            e.Handled = true;
            return;
        }
        _isDragging = true;
        CaptureMouse();
        UpdateFromPoint(e.GetPosition(this).Y);
        e.Handled = true;
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        if (_isDragging)
        {
            UpdateFromPoint(e.GetPosition(this).Y);
        }
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        if (_isDragging)
        {
            _isDragging = false;
            ReleaseMouseCapture();
            e.Handled = true;
        }
    }

    protected override void OnMouseWheel(MouseWheelEventArgs e)
    {
        double step = (Keyboard.Modifiers & ModifierKeys.Shift) != 0 ? 0.1 : 0.5;
        Value += (e.Delta > 0 ? step : -step);
        e.Handled = true;
    }

    protected override void OnKeyDown(System.Windows.Input.KeyEventArgs e)
    {
        double step = (Keyboard.Modifiers & ModifierKeys.Shift) != 0 ? 0.1 : 1.0;
        if (e.Key == Key.Up)
        {
            Value += step;
            e.Handled = true;
        }
        else if (e.Key == Key.Down)
        {
            Value -= step;
            e.Handled = true;
        }
        else if (e.Key == Key.PageUp)
        {
            Value += 3.0;
            e.Handled = true;
        }
        else if (e.Key == Key.PageDown)
        {
            Value -= 3.0;
            e.Handled = true;
        }
        base.OnKeyDown(e);
    }

    private void UpdateFromPoint(double y)
    {
        const double padY = 14.0;
        double trackHeight = Math.Max(1.0, ActualHeight - padY * 2);
        double norm = 1.0 - Math.Clamp((y - padY) / trackHeight, 0.0, 1.0);
        Value = Minimum + norm * (Maximum - Minimum);
    }
}
