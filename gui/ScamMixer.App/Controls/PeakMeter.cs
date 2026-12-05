using System.Windows;
using System.Windows.Media;
using System.Windows.Threading;
using Brush = System.Windows.Media.Brush;
using Color = System.Windows.Media.Color;
using Pen = System.Windows.Media.Pen;
using Point = System.Windows.Point;
using SolidColorBrush = System.Windows.Media.SolidColorBrush;

namespace ScamMixer.App.Controls;

public sealed class PeakMeter : FrameworkElement
{
    private static readonly Brush DefaultWellBrush = CreateFrozenBrush(0x07, 0x08, 0x0C);
    private static readonly Brush DefaultWellBorderBrush = CreateFrozenBrush(0x27, 0x2D, 0x40);

    public static readonly DependencyProperty LeftLevelProperty =
        DependencyProperty.Register(nameof(LeftLevel), typeof(float), typeof(PeakMeter),
            new FrameworkPropertyMetadata(0.0f, OnLevelChanged));

    public static readonly DependencyProperty RightLevelProperty =
        DependencyProperty.Register(nameof(RightLevel), typeof(float), typeof(PeakMeter),
            new FrameworkPropertyMetadata(0.0f, OnLevelChanged));

    public static readonly DependencyProperty ClippedProperty =
        DependencyProperty.Register(nameof(Clipped), typeof(bool), typeof(PeakMeter),
            new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty WellBrushProperty =
        DependencyProperty.Register(nameof(WellBrush), typeof(Brush), typeof(PeakMeter),
            new FrameworkPropertyMetadata(DefaultWellBrush, FrameworkPropertyMetadataOptions.AffectsRender));

    public static readonly DependencyProperty WellBorderBrushProperty =
        DependencyProperty.Register(nameof(WellBorderBrush), typeof(Brush), typeof(PeakMeter),
            new FrameworkPropertyMetadata(DefaultWellBorderBrush, FrameworkPropertyMetadataOptions.AffectsRender, OnWellBorderBrushChanged));

    private double _normL;
    private double _normR;
    private double _holdL;
    private double _holdR;
    private long _holdTickL;
    private long _holdTickR;
    private int _renderedQL = -1;
    private int _renderedQR = -1;
    private int _renderedQHoldL = -1;
    private int _renderedQHoldR = -1;

    private double _cachedW = -1;
    private double _cachedH = -1;
    private Rect _clipRect;
    private Rect _wellLRect;
    private Rect _wellRRect;
    private double _barAreaY;
    private double _barAreaH;
    private double _barW;
    private double _innerW;

    private Pen? _cachedClipPen;
    private Pen? _cachedWellPen;
    private DispatcherTimer? _holdExpireTimer;

    private static readonly Brush PeakTickBrush = CreateFrozenBrush(0xF8, 0xFA, 0xFC);
    private static readonly Brush ClipBrush = CreateFrozenBrush(0xEF, 0x44, 0x44);
    private static readonly Brush ClipIdleBrush = CreateFrozenBrush(0x26, 0x18, 0x1B);
    private static readonly Brush MeterGradient = CreateMeterGradient();

    public PeakMeter()
    {
        SnapsToDevicePixels = true;
        SetResourceReference(WellBrushProperty, "BgWellBrush");
        SetResourceReference(WellBorderBrushProperty, "BorderSubtleBrush");
        Unloaded += (_, _) => _holdExpireTimer?.Stop();
    }

    private static Brush CreateFrozenBrush(byte r, byte g, byte b)
    {
        var brush = new SolidColorBrush(Color.FromRgb(r, g, b));
        brush.Freeze();
        return brush;
    }

    private static Brush CreateMeterGradient()
    {
        var g = new LinearGradientBrush
        {
            StartPoint = new Point(0, 1),
            EndPoint = new Point(0, 0)
        };
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0x16, 0xA3, 0x4A), 0.0));  // Clean Signal Green
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0x22, 0xC5, 0x5E), 0.65)); // Bright Green (-21 dB)
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0xFA, 0xCC, 0x15), 0.85)); // Headroom Gold (-9 dB)
        g.GradientStops.Add(new GradientStop(Color.FromRgb(0xEF, 0x44, 0x44), 1.0));  // Peak Red (0 dB)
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

    public Brush WellBrush
    {
        get => (Brush)GetValue(WellBrushProperty);
        set => SetValue(WellBrushProperty, value);
    }

    public Brush WellBorderBrush
    {
        get => (Brush)GetValue(WellBorderBrushProperty);
        set => SetValue(WellBorderBrushProperty, value);
    }

    private static void OnWellBorderBrushChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is PeakMeter meter)
        {
            meter._cachedClipPen = null;
            meter._cachedWellPen = null;
        }
    }

    private static void OnLevelChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not PeakMeter meter) return;

        long now = Environment.TickCount64;
        double nl = LinearToNorm(meter.LeftLevel);
        double nr = LinearToNorm(meter.RightLevel);
        meter._normL = nl;
        meter._normR = nr;

        if (nl >= meter._holdL || (now - meter._holdTickL) > 1100)
        {
            meter._holdL = nl;
            meter._holdTickL = now;
        }
        if (nr >= meter._holdR || (now - meter._holdTickR) > 1100)
        {
            meter._holdR = nr;
            meter._holdTickR = now;
        }

        if ((meter._holdL > 0.02 && nl < meter._holdL) || (meter._holdR > 0.02 && nr < meter._holdR))
        {
            meter.EnsureHoldExpireTimer();
        }

        int qL = (int)(nl * 256.0 + 0.5);
        int qR = (int)(nr * 256.0 + 0.5);
        int qHoldL = (int)(meter._holdL * 256.0 + 0.5);
        int qHoldR = (int)(meter._holdR * 256.0 + 0.5);

        if (qL != meter._renderedQL ||
            qR != meter._renderedQR ||
            qHoldL != meter._renderedQHoldL ||
            qHoldR != meter._renderedQHoldR)
        {
            meter.InvalidateVisual();
        }
    }

    private void EnsureHoldExpireTimer()
    {
        if (_holdExpireTimer is null)
        {
            _holdExpireTimer = new DispatcherTimer(DispatcherPriority.Background)
            {
                Interval = TimeSpan.FromMilliseconds(300)
            };
            _holdExpireTimer.Tick += (_, _) => OnHoldExpireTick();
        }
        if (!_holdExpireTimer.IsEnabled)
        {
            _holdExpireTimer.Start();
        }
    }

    private void OnHoldExpireTick()
    {
        long now = Environment.TickCount64;
        bool changed = false;

        if (_holdL > 0.02 && (now - _holdTickL) > 1100)
        {
            _holdL = _normL;
            _holdTickL = now;
            changed = true;
        }
        if (_holdR > 0.02 && (now - _holdTickR) > 1100)
        {
            _holdR = _normR;
            _holdTickR = now;
            changed = true;
        }

        if (_holdL <= 0.02 && _holdR <= 0.02)
        {
            _holdExpireTimer?.Stop();
        }

        if (changed)
        {
            InvalidateVisual();
        }
    }

    private static double LinearToNorm(float linear)
    {
        if (linear <= 1.0e-5f) return 0.0;
        float db = 20.0f * MathF.Log10(linear);
        return Math.Clamp((db + 60.0) / 60.0, 0.0, 1.0);
    }

    private void EnsureCachedPensAndLayout(double w, double h)
    {
        if (_cachedClipPen is null)
        {
            var clipPen = new Pen(WellBorderBrush, 0.6);
            if (clipPen.CanFreeze) clipPen.Freeze();
            _cachedClipPen = clipPen;
        }
        if (_cachedWellPen is null)
        {
            var wellPen = new Pen(WellBorderBrush, 0.8);
            if (wellPen.CanFreeze) wellPen.Freeze();
            _cachedWellPen = wellPen;
        }
        if (Math.Abs(w - _cachedW) > 0.1 || Math.Abs(h - _cachedH) > 0.1)
        {
            _cachedW = w;
            _cachedH = h;
            const double clipLedH = 4.5;
            const double gap = 3.0;
            _barAreaY = clipLedH + gap;
            _barAreaH = Math.Max(4.0, h - _barAreaY);
            _barW = Math.Max(3.0, (w - 3.0) * 0.5);
            _innerW = Math.Max(1.0, _barW - 1.0);
            _clipRect = new Rect(0, 0, w, clipLedH);
            _wellLRect = new Rect(0, _barAreaY, _barW, _barAreaH);
            _wellRRect = new Rect(_barW + 3.0, _barAreaY, _barW, _barAreaH);
        }
    }

    protected override void OnRender(DrawingContext dc)
    {
        double w = ActualWidth;
        double h = ActualHeight;
        if (w <= 4 || h <= 16) return;

        EnsureCachedPensAndLayout(w, h);

        // Clip LED indicator
        dc.DrawRectangle(Clipped ? ClipBrush : ClipIdleBrush, _cachedClipPen, _clipRect);

        // Stereo meter wells
        dc.DrawRectangle(WellBrush, _cachedWellPen, _wellLRect);
        dc.DrawRectangle(WellBrush, _cachedWellPen, _wellRRect);

        double normL = _normL;
        double normR = _normR;

        if (normL > 0.005)
        {
            double fillH = normL * _barAreaH;
            dc.DrawRectangle(MeterGradient, null, new Rect(0.5, _barAreaY + _barAreaH - fillH, _innerW, fillH));
        }
        if (normR > 0.005)
        {
            double fillH = normR * _barAreaH;
            dc.DrawRectangle(MeterGradient, null, new Rect(_barW + 3.5, _barAreaY + _barAreaH - fillH, _innerW, fillH));
        }

        // Peak-hold ticks
        if (_holdL > 0.02)
        {
            double hy = _barAreaY + _barAreaH - _holdL * _barAreaH;
            dc.DrawRectangle(PeakTickBrush, null, new Rect(0.5, hy, _innerW, 1.5));
        }
        if (_holdR > 0.02)
        {
            double hy = _barAreaY + _barAreaH - _holdR * _barAreaH;
            dc.DrawRectangle(PeakTickBrush, null, new Rect(_barW + 3.5, hy, _innerW, 1.5));
        }

        _renderedQL = (int)(normL * 256.0 + 0.5);
        _renderedQR = (int)(normR * 256.0 + 0.5);
        _renderedQHoldL = (int)(_holdL * 256.0 + 0.5);
        _renderedQHoldR = (int)(_holdR * 256.0 + 0.5);
    }
}
