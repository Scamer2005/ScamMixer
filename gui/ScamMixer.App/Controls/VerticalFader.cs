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
            new FrameworkPropertyMetadata(new SolidColorBrush(Color.FromRgb(0x2D, 0xD4, 0xBF)), FrameworkPropertyMetadataOptions.AffectsRender));

    private bool _isDragging;

    static VerticalFader()
    {
        FocusableProperty.OverrideMetadata(typeof(VerticalFader), new FrameworkPropertyMetadata(true));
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

    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth;
        double h = ActualHeight;
        if (w <= 0 || h <= 24) return;

        const double padY = 12.0;
        double trackHeight = h - padY * 2;
        double trackX = w * 0.56;

        // Track background slot
        var trackRect = new Rect(trackX - 3, padY, 6, trackHeight);
        dc.DrawRoundedRectangle(new SolidColorBrush(Color.FromRgb(0x0B, 0x0D, 0x11)), new Pen(new SolidColorBrush(Color.FromRgb(0x28, 0x30, 0x3E)), 1), trackRect, 3, 3);

        // dB scale ticks on left side
        double[] ticks = [12, 6, 0, -6, -12, -24, -40, -60];
        var tickPen = new Pen(new SolidColorBrush(Color.FromRgb(0x3B, 0x45, 0x56)), 1);
        var zeroPen = new Pen(new SolidColorBrush(Color.FromRgb(0x64, 0x74, 0x8B)), 1.2);
        var labelBrush = new SolidColorBrush(Color.FromRgb(0x7C, 0x87, 0x9B));
        var typeface = new Typeface(new FontFamily("Consolas"), FontStyles.Normal, FontWeights.Normal, FontStretches.Normal);
        double dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip;

        foreach (double db in ticks)
        {
            double normTick = (db - Minimum) / (Maximum - Minimum);
            double y = padY + (1.0 - normTick) * trackHeight;
            dc.DrawLine(db == 0 ? zeroPen : tickPen, new Point(trackX - 13, y), new Point(trackX - 5, y));

            string txt = db <= -60 ? "-∞" : (db > 0 ? $"+{db:0}" : $"{db:0}");
            var ft = new FormattedText(txt, CultureInfo.InvariantCulture, FlowDirection.RightToLeft, typeface, 9.5, labelBrush, dpi);
            dc.DrawText(ft, new Point(trackX - 16, y - ft.Height * 0.5));
        }

        // Active fill bar
        double normVal = Math.Clamp((Value - Minimum) / (Maximum - Minimum), 0.0, 1.0);
        double thumbY = padY + (1.0 - normVal) * trackHeight;
        double fillHeight = (padY + trackHeight) - thumbY;
        if (fillHeight > 1.0)
        {
            var fillRect = new Rect(trackX - 2, thumbY, 4, fillHeight);
            dc.DrawRoundedRectangle(AccentBrush, null, fillRect, 2, 2);
        }

        // Precision machined fader cap
        const double thumbW = 30.0;
        const double thumbH = 16.0;
        var capRect = new Rect(trackX - thumbW * 0.5, thumbY - thumbH * 0.5, thumbW, thumbH);
        var capFill = new LinearGradientBrush(
            Color.FromRgb(0x35, 0x3E, 0x4E),
            Color.FromRgb(0x21, 0x27, 0x33),
            90.0);
        dc.DrawRoundedRectangle(capFill, new Pen(new SolidColorBrush(Color.FromRgb(0x52, 0x60, 0x77)), 1), capRect, 3, 3);
        dc.DrawLine(new Pen(AccentBrush, 1.5), new Point(capRect.Left + 4, thumbY), new Point(capRect.Right - 4, thumbY));
    }

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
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

    private void UpdateFromPoint(double y)
    {
        const double padY = 12.0;
        double trackHeight = Math.Max(1.0, ActualHeight - padY * 2);
        double norm = 1.0 - Math.Clamp((y - padY) / trackHeight, 0.0, 1.0);
        Value = Minimum + norm * (Maximum - Minimum);
    }
}
