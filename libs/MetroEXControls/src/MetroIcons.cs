using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace MetroEXControls {
    public enum MetroIconKind {
        // App Toolbar
        FolderOpen,
        TextureDb,
        Tools,
        Settings,
        Info,
        Console,
        Language,

        // 3D & 2D Viewport Context Bars
        Focus,
        Camera,
        Shading,
        Overlays,
        Rig,
        Attach,
        AutoHud,
        HudProps,
        FaceTarget,
        Alpha,
        FxFlame,
        Reset,
        Audio,
        Model3D,
        Mouse,

        // Explorer Header
        DeepCollapse,
        CollapseAll,
        ExportFiltered,

        // Character & Mutant Modules
        HumanArmor,
        MutantArmor
    }

    /// <summary>
    /// Procedural vector GDI+ icon library styled for Metro 2033 Redux Tactical Dark UI.
    /// Automatically delegates to MetroGameArtPack (unified Metro archive stencils) when loaded & enabled,
    /// with seamless fallback to crisp procedural line art cached by (kind, size, color).
    /// </summary>
    public static class MetroIcons {
        private sealed class BoundsBox {
            public readonly Rectangle Rect;
            public BoundsBox(Rectangle rect) { Rect = rect; }
        }

        private static readonly Dictionary<string, Bitmap> _cache = new Dictionary<string, Bitmap>();
        private static readonly ConditionalWeakTable<Image, BoundsBox> _visibleBoundsCache =
            new ConditionalWeakTable<Image, BoundsBox>();

        /// <summary>
        /// Computes and caches the tight bounding box of visible (alpha &gt; 24) pixels inside any icon bitmap.
        /// Used by MetroChrome.EnableCenteredIconButton and DarkToolStripRenderer for exact mathematical centering.
        /// </summary>
        public static Rectangle GetVisibleBounds(Image img) {
            if (img == null) {
                return Rectangle.Empty;
            }
            if (_visibleBoundsCache.TryGetValue(img, out BoundsBox cached)) {
                return cached.Rect;
            }
            int w, h;
            try {
                w = img.Width;
                h = img.Height;
            } catch {
                return Rectangle.Empty;
            }
            if (w <= 0 || h <= 0) {
                return Rectangle.Empty;
            }
            Rectangle result = new Rectangle(0, 0, w, h);
            if (img is Bitmap bmp) {
                try {
                    BitmapData bd = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
                    try {
                        byte[] row = new byte[w * 4];
                        int minX = w, minY = h, maxX = -1, maxY = -1;
                        for (int y = 0; y < h; ++y) {
                            Marshal.Copy(IntPtr.Add(bd.Scan0, y * bd.Stride), row, 0, row.Length);
                            for (int x = 0; x < w; ++x) {
                                if (row[x * 4 + 3] > 24) {
                                    if (x < minX) minX = x;
                                    if (x > maxX) maxX = x;
                                    if (y < minY) minY = y;
                                    if (y > maxY) maxY = y;
                                }
                            }
                        }
                        if (maxX >= minX && maxY >= minY) {
                            result = new Rectangle(minX, minY, maxX - minX + 1, maxY - minY + 1);
                        }
                    } finally {
                        bmp.UnlockBits(bd);
                    }
                } catch {
                    result = new Rectangle(0, 0, w, h);
                }
            }
            try {
                _visibleBoundsCache.Add(img, new BoundsBox(result));
            } catch {
                // Concurrent cache race: safe to ignore
            }
            return result;
        }

        public static Image Get(MetroIconKind kind, int size = 16, Color? tint = null) {
            return Get(kind, size, tint, true);
        }

        public static Image Get(MetroIconKind kind, int size, Color? tint, bool shadow) {
            Color col = tint ?? MetroTheme.TextPrimary;
            if (MetroGameArtPack.Enabled && MetroGameArtPack.IsLoaded) {
                Bitmap art = MetroGameArtPack.TryGetIcon(kind, size, col, shadow);
                if (art != null) {
                    return art;
                }
            }

            string key = ((int)kind) + "_" + size + "_" + col.ToArgb();
            if (_cache.TryGetValue(key, out Bitmap existing)) {
                return existing;
            }

            Bitmap bmp = new Bitmap(size, size, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
            using (Graphics g = Graphics.FromImage(bmp)) {
                g.Clear(Color.Transparent);
                g.SmoothingMode = SmoothingMode.AntiAlias;
                g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                DrawGlyph(g, kind, size, col);
            }
            _cache[key] = bmp;
            return bmp;
        }

        /// <summary>
        /// Returns a unified-palette, optically centered icon for any Meshes panel subgroup.
        /// Uses MetroGameArtPack (8 embedded stencils + 13 procedural Metro stencils + 9 cleaned ui_equipment_2 sprites
        /// + 19 ui_attachments weapon sprites), falling back cleanly to vector MetroIcons if unavailable.
        /// </summary>
        public static Image GetModuleIcon(ModuleIconKind kind, string optionId, string displayName, int size, Color? tint = null, bool shadow = true) {
            Color col = tint ?? MetroTheme.TextPrimary;
            if (MetroGameArtPack.Enabled) {
                Bitmap art = MetroGameArtPack.TryGetModuleIcon(kind, optionId, displayName, size, col, shadow);
                if (art != null) {
                    return art;
                }
            }

            // Graceful vector fallback when game archive isn't opened (only needed for the 9 ui_equipment_2 sprites or WeaponAuto)
            switch (kind) {
                case ModuleIconKind.WeaponAuto:
                    return Get(MetroIconKind.Attach, Math.Max(14, size - 2), col, shadow);
                case ModuleIconKind.Gasmask:
                case ModuleIconKind.GasmaskFilter:
                    return Get(MetroIconKind.HudProps, size, col, shadow);
                case ModuleIconKind.NightVision:
                    return Get(MetroIconKind.FaceTarget, size, col, shadow);
                case ModuleIconKind.MutantCarapace:
                case ModuleIconKind.MutantOrganic:
                    return Get(MetroIconKind.MutantArmor, size, col, shadow);
                case ModuleIconKind.Lighter:
                    return Get(MetroIconKind.FxFlame, size, col, shadow);
                default:
                    return Get(MetroIconKind.HumanArmor, size, col, shadow);
            }
        }

        private static void DrawGlyph(Graphics g, MetroIconKind kind, int size, Color col) {
            float s = size / 16.0f;
            float pw = Math.Max(1.25f, 1.45f * s);
            using (var pen = new Pen(col, pw))
            using (var thinPen = new Pen(col, Math.Max(1.0f, 1.15f * s)))
            using (var br = new SolidBrush(col)) {
                pen.LineJoin = LineJoin.Miter;
                pen.StartCap = LineCap.Square;
                pen.EndCap = LineCap.Square;

                switch (kind) {
                    case MetroIconKind.FolderOpen: {
                        PointF[] tab = {
                            new PointF(1.5f * s, 12.5f * s),
                            new PointF(1.5f * s, 3.5f * s),
                            new PointF(6.2f * s, 3.5f * s),
                            new PointF(7.8f * s, 5.2f * s),
                            new PointF(13.5f * s, 5.2f * s),
                            new PointF(13.5f * s, 7.2f * s)
                        };
                        g.DrawLines(pen, tab);
                        PointF[] front = {
                            new PointF(1.5f * s, 12.5f * s),
                            new PointF(3.3f * s, 7.2f * s),
                            new PointF(14.5f * s, 7.2f * s),
                            new PointF(12.8f * s, 12.5f * s),
                            new PointF(1.5f * s, 12.5f * s)
                        };
                        g.DrawPolygon(pen, front);
                        break;
                    }
                    case MetroIconKind.TextureDb: {
                        // 2x2 tactical texture swatch grid
                        float q = 5.0f * s;
                        g.DrawRectangle(pen, 2.0f * s, 2.0f * s, q, q);
                        g.DrawRectangle(pen, 9.0f * s, 2.0f * s, q, q);
                        g.DrawRectangle(pen, 2.0f * s, 9.0f * s, q, q);
                        g.FillRectangle(br, 9.0f * s, 9.0f * s, q, q);
                        break;
                    }
                    case MetroIconKind.Tools: {
                        // Diagonal wrench / spanner
                        g.DrawLine(pen, 3.2f * s, 12.8f * s, 9.8f * s, 6.2f * s);
                        g.DrawArc(pen, 8.2f * s, 1.8f * s, 5.8f * s, 5.8f * s, -20, 250);
                        g.FillEllipse(br, 2.2f * s, 11.4f * s, 2.8f * s, 2.8f * s);
                        break;
                    }
                    case MetroIconKind.Settings: {
                        // Tactical hex/gear ring
                        g.DrawEllipse(pen, 5.2f * s, 5.2f * s, 5.6f * s, 5.6f * s);
                        for (int i = 0; i < 6; ++i) {
                            double ang = i * Math.PI / 3.0;
                            float x1 = 8.0f * s + (float)(Math.Cos(ang) * 4.2f * s);
                            float y1 = 8.0f * s + (float)(Math.Sin(ang) * 4.2f * s);
                            float x2 = 8.0f * s + (float)(Math.Cos(ang) * 6.4f * s);
                            float y2 = 8.0f * s + (float)(Math.Sin(ang) * 6.4f * s);
                            g.DrawLine(pen, x1, y1, x2, y2);
                        }
                        break;
                    }
                    case MetroIconKind.Info: {
                        g.DrawRectangle(pen, 2.0f * s, 2.0f * s, 12.0f * s, 12.0f * s);
                        g.FillRectangle(br, 7.2f * s, 4.3f * s, 1.7f * s, 1.7f * s);
                        g.DrawLine(pen, 8.0f * s, 7.6f * s, 8.0f * s, 11.8f * s);
                        break;
                    }
                    case MetroIconKind.Console: {
                        g.DrawRectangle(pen, 1.5f * s, 2.5f * s, 13.0f * s, 11.0f * s);
                        g.DrawLine(pen, 4.2f * s, 6.0f * s, 6.8f * s, 8.2f * s);
                        g.DrawLine(pen, 6.8f * s, 8.2f * s, 4.2f * s, 10.4f * s);
                        g.DrawLine(pen, 8.4f * s, 10.4f * s, 11.8f * s, 10.4f * s);
                        break;
                    }
                    case MetroIconKind.Language: {
                        g.DrawEllipse(pen, 2.0f * s, 2.0f * s, 12.0f * s, 12.0f * s);
                        g.DrawEllipse(thinPen, 5.2f * s, 2.0f * s, 5.6f * s, 12.0f * s);
                        g.DrawLine(thinPen, 2.2f * s, 8.0f * s, 13.8f * s, 8.0f * s);
                        break;
                    }
                    case MetroIconKind.Focus: {
                        // Tactical target reticle brackets + center dot
                        float a = 2.0f * s, b = 14.0f * s, arm = 3.6f * s;
                        g.DrawLine(pen, a, a, a + arm, a); g.DrawLine(pen, a, a, a, a + arm);
                        g.DrawLine(pen, b - arm, a, b, a); g.DrawLine(pen, b, a, b, a + arm);
                        g.DrawLine(pen, a, b, a + arm, b); g.DrawLine(pen, a, b - arm, a, b);
                        g.DrawLine(pen, b - arm, b, b, b); g.DrawLine(pen, b, b - arm, b, b);
                        g.FillRectangle(br, 6.7f * s, 6.7f * s, 2.6f * s, 2.6f * s);
                        break;
                    }
                    case MetroIconKind.Camera: {
                        g.DrawRectangle(pen, 1.6f * s, 4.2f * s, 9.0f * s, 7.6f * s);
                        PointF[] lens = {
                            new PointF(10.8f * s, 6.8f * s),
                            new PointF(14.4f * s, 4.6f * s),
                            new PointF(14.4f * s, 11.4f * s),
                            new PointF(10.8f * s, 9.2f * s)
                        };
                        g.DrawPolygon(pen, lens);
                        break;
                    }
                    case MetroIconKind.Shading: {
                        // Half-lit sphere (PBR / shading)
                        g.DrawEllipse(pen, 2.2f * s, 2.2f * s, 11.6f * s, 11.6f * s);
                        g.FillPie(br, 2.2f * s, 2.2f * s, 11.6f * s, 11.6f * s, -90, 180);
                        break;
                    }
                    case MetroIconKind.Overlays: {
                        // Stacked isometric diamond layers
                        PointF[] top = {
                            new PointF(8.0f * s, 2.2f * s),
                            new PointF(14.0f * s, 5.4f * s),
                            new PointF(8.0f * s, 8.6f * s),
                            new PointF(2.0f * s, 5.4f * s)
                        };
                        g.DrawPolygon(pen, top);
                        g.DrawLines(pen, new[] {
                            new PointF(2.0f * s, 8.6f * s),
                            new PointF(8.0f * s, 11.6f * s),
                            new PointF(14.0f * s, 8.6f * s)
                        });
                        g.DrawLines(thinPen, new[] {
                            new PointF(2.0f * s, 11.2f * s),
                            new PointF(8.0f * s, 14.0f * s),
                            new PointF(14.0f * s, 11.2f * s)
                        });
                        break;
                    }
                    case MetroIconKind.Rig: {
                        // Skeleton joint diamond & axis node
                        g.DrawEllipse(pen, 2.0f * s, 2.0f * s, 3.8f * s, 3.8f * s);
                        g.DrawEllipse(pen, 10.2f * s, 10.2f * s, 3.8f * s, 3.8f * s);
                        g.DrawLine(pen, 5.2f * s, 5.2f * s, 10.6f * s, 10.6f * s);
                        g.DrawLine(thinPen, 7.0f * s, 9.0f * s, 9.0f * s, 7.0f * s);
                        break;
                    }
                    case MetroIconKind.Attach: {
                        // Tactical chain link / weapon mount
                        g.DrawRectangle(pen, 2.0f * s, 5.5f * s, 6.2f * s, 5.0f * s);
                        g.DrawRectangle(pen, 7.8f * s, 5.5f * s, 6.2f * s, 5.0f * s);
                        break;
                    }
                    case MetroIconKind.AutoHud: {
                        // Sharp lightning bolt (auto-sync)
                        PointF[] bolt = {
                            new PointF(9.5f * s, 1.6f * s),
                            new PointF(3.6f * s, 8.6f * s),
                            new PointF(7.8f * s, 8.6f * s),
                            new PointF(6.5f * s, 14.4f * s),
                            new PointF(12.4f * s, 7.2f * s),
                            new PointF(8.2f * s, 7.2f * s)
                        };
                        g.FillPolygon(br, bolt);
                        break;
                    }
                    case MetroIconKind.HudProps: {
                        // Gas mask / tactical visor icon
                        g.DrawEllipse(pen, 2.2f * s, 3.0f * s, 11.6f * s, 8.6f * s);
                        g.FillEllipse(br, 4.6f * s, 5.8f * s, 2.5f * s, 2.5f * s);
                        g.FillEllipse(br, 8.9f * s, 5.8f * s, 2.5f * s, 2.5f * s);
                        g.DrawRectangle(pen, 6.0f * s, 11.2f * s, 4.0f * s, 2.8f * s);
                        break;
                    }
                    case MetroIconKind.FaceTarget: {
                        // Crosshair + head silhouette
                        g.DrawEllipse(pen, 5.0f * s, 3.0f * s, 6.0f * s, 6.4f * s);
                        g.DrawArc(pen, 2.6f * s, 10.2f * s, 10.8f * s, 6.0f * s, 195, 150);
                        g.DrawLine(thinPen, 1.4f * s, 6.2f * s, 3.6f * s, 6.2f * s);
                        g.DrawLine(thinPen, 12.4f * s, 6.2f * s, 14.6f * s, 6.2f * s);
                        break;
                    }
                    case MetroIconKind.Alpha: {
                        // Checkerboard transparency icon
                        float cell = 4.0f * s;
                        g.DrawRectangle(thinPen, 2.0f * s, 2.0f * s, 12.0f * s, 12.0f * s);
                        g.FillRectangle(br, 2.0f * s, 2.0f * s, cell, cell);
                        g.FillRectangle(br, 10.0f * s, 2.0f * s, cell, cell);
                        g.FillRectangle(br, 6.0f * s, 6.0f * s, cell, cell);
                        g.FillRectangle(br, 2.0f * s, 10.0f * s, cell, cell);
                        g.FillRectangle(br, 10.0f * s, 10.0f * s, cell, cell);
                        break;
                    }
                    case MetroIconKind.FxFlame: {
                        PointF[] flame = {
                            new PointF(8.0f * s, 1.8f * s),
                            new PointF(12.2f * s, 7.6f * s),
                            new PointF(11.4f * s, 12.4f * s),
                            new PointF(8.0f * s, 14.2f * s),
                            new PointF(4.6f * s, 12.4f * s),
                            new PointF(3.8f * s, 7.6f * s)
                        };
                        g.FillPolygon(br, flame);
                        break;
                    }
                    case MetroIconKind.Reset: {
                        g.DrawArc(pen, 2.6f * s, 2.6f * s, 10.8f * s, 10.8f * s, 30, 290);
                        g.DrawLines(pen, new[] {
                            new PointF(10.8f * s, 2.0f * s),
                            new PointF(13.6f * s, 4.6f * s),
                            new PointF(10.2f * s, 5.6f * s)
                        });
                        break;
                    }
                    case MetroIconKind.Audio: {
                        PointF[] cone = {
                            new PointF(2.2f * s, 6.0f * s),
                            new PointF(5.4f * s, 6.0f * s),
                            new PointF(9.2f * s, 3.0f * s),
                            new PointF(9.2f * s, 13.0f * s),
                            new PointF(5.4f * s, 10.0f * s),
                            new PointF(2.2f * s, 10.0f * s)
                        };
                        g.FillPolygon(br, cone);
                        g.DrawArc(thinPen, 8.6f * s, 5.0f * s, 3.6f * s, 6.0f * s, -50, 100);
                        g.DrawArc(thinPen, 10.2f * s, 3.2f * s, 4.4f * s, 9.6f * s, -55, 110);
                        break;
                    }
                    case MetroIconKind.Model3D: {
                        PointF top = new PointF(8.0f * s, 1.8f * s);
                        PointF tl  = new PointF(2.4f * s, 4.8f * s);
                        PointF tr  = new PointF(13.6f * s, 4.8f * s);
                        PointF mid = new PointF(8.0f * s, 7.8f * s);
                        PointF bl  = new PointF(2.4f * s, 11.2f * s);
                        PointF brp = new PointF(13.6f * s, 11.2f * s);
                        PointF bot = new PointF(8.0f * s, 14.2f * s);
                        g.DrawPolygon(pen, new[] { top, tr, brp, bot, bl, tl });
                        g.DrawLine(thinPen, tl, mid);
                        g.DrawLine(thinPen, tr, mid);
                        g.DrawLine(thinPen, mid, bot);
                        break;
                    }
                    case MetroIconKind.Mouse: {
                        g.DrawRectangle(pen, 4.0f * s, 2.0f * s, 8.0f * s, 12.0f * s);
                        g.DrawLine(thinPen, 4.0f * s, 6.5f * s, 12.0f * s, 6.5f * s);
                        g.DrawLine(thinPen, 8.0f * s, 2.0f * s, 8.0f * s, 6.5f * s);
                        break;
                    }
                    case MetroIconKind.DeepCollapse: {
                        // Recursive nested fold arrows (nested chevrons)
                        g.DrawLines(pen, new[] { new PointF(3.5f * s, 6.8f * s), new PointF(8.0f * s, 3.0f * s), new PointF(12.5f * s, 6.8f * s) });
                        g.DrawLines(pen, new[] { new PointF(3.5f * s, 11.8f * s), new PointF(8.0f * s, 8.0f * s), new PointF(12.5f * s, 11.8f * s) });
                        break;
                    }
                    case MetroIconKind.CollapseAll: {
                        // Collapse box with minus
                        g.DrawRectangle(pen, 2.4f * s, 2.4f * s, 11.2f * s, 11.2f * s);
                        g.DrawLine(pen, 5.2f * s, 8.0f * s, 10.8f * s, 8.0f * s);
                        break;
                    }
                    case MetroIconKind.ExportFiltered: {
                        // Box + up-right export arrow
                        g.DrawLines(pen, new[] {
                            new PointF(7.2f * s, 3.2f * s),
                            new PointF(2.4f * s, 3.2f * s),
                            new PointF(2.4f * s, 13.6f * s),
                            new PointF(12.8f * s, 13.6f * s),
                            new PointF(12.8f * s, 8.8f * s)
                        });
                        g.DrawLine(pen, 7.2f * s, 8.8f * s, 13.6f * s, 2.4f * s);
                        g.DrawLines(pen, new[] { new PointF(9.6f * s, 2.4f * s), new PointF(13.6f * s, 2.4f * s), new PointF(13.6f * s, 6.4f * s) });
                        break;
                    }
                    case MetroIconKind.HumanArmor: {
                        // H1: Tactical Plate Carrier Vest (vector fallback matching Metro stencil H1)
                        PointF[] vest = {
                            new PointF(4.4f * s, 2.0f * s),
                            new PointF(6.2f * s, 2.0f * s),
                            new PointF(6.8f * s, 4.2f * s),
                            new PointF(9.2f * s, 4.2f * s),
                            new PointF(9.8f * s, 2.0f * s),
                            new PointF(11.6f * s, 2.0f * s),
                            new PointF(12.6f * s, 5.2f * s),
                            new PointF(13.8f * s, 6.8f * s),
                            new PointF(13.4f * s, 13.8f * s),
                            new PointF(2.6f * s, 13.8f * s),
                            new PointF(2.2f * s, 6.8f * s),
                            new PointF(3.4f * s, 5.2f * s)
                        };
                        g.DrawPolygon(pen, vest);
                        g.DrawLine(thinPen, 4.8f * s, 7.4f * s, 11.2f * s, 7.4f * s);
                        g.DrawLine(thinPen, 4.2f * s, 9.8f * s, 11.8f * s, 9.8f * s);
                        g.DrawLine(thinPen, 4.2f * s, 12.0f * s, 11.8f * s, 12.0f * s);
                        break;
                    }
                    case MetroIconKind.MutantArmor: {
                        // M1: Segmented Chitin Carapace (vector fallback matching Metro stencil M1)
                        g.DrawArc(pen, 3.0f * s, 2.0f * s, 10.0f * s, 5.6f * s, 185, 170);
                        g.DrawArc(pen, 2.2f * s, 4.8f * s, 11.6f * s, 5.2f * s, 195, 150);
                        g.DrawArc(pen, 3.0f * s, 8.0f * s, 10.0f * s, 4.8f * s, 200, 140);
                        g.DrawArc(pen, 4.4f * s, 11.0f * s, 7.2f * s, 3.8f * s, 205, 130);
                        g.DrawLine(thinPen, 8.0f * s, 2.2f * s, 8.0f * s, 13.4f * s);
                        break;
                    }
                }
            }
        }

        /// <summary>
        /// Builds the 11-icon Metro 2033 tactical Explorer ImageList preserving exact MainForm index mapping:
        /// 0=folder_closed, 1=folder_open, 2=file, 3=bin_unkn, 4=bin_archive, 5=bin_editable,
        /// 6=texture, 7=motion, 8=sound, 9=model, 10=localization.
        /// </summary>
        public static ImageList CreateExplorerImageList() {
            ImageList il = new ImageList();
            il.ColorDepth = ColorDepth.Depth32Bit;
            il.ImageSize = new Size(16, 16);
            il.TransparentColor = Color.Transparent;

            Color colFolderClosed = Color.FromArgb(184, 147, 90);  // Weathered bronze
            Color colFolderOpen   = Color.FromArgb(224, 174, 96);  // Lit brass
            Color colFile         = Color.FromArgb(158, 150, 139); // Bone gray
            Color colBin          = Color.FromArgb(128, 146, 162); // Steel slate
            Color colTexture      = MetroTheme.AccentSteel;        // #6C95AD
            Color colMotion       = MetroTheme.AccentHover;        // #F29B38
            Color colSound        = MetroTheme.StatusOk;           // #5EC452
            Color colModel        = MetroTheme.AccentPrimary;      // #E27C27
            Color colLoc          = MetroTheme.StatusWarn;         // #E8A838

            il.Images.Add("folder_closed.png", RenderTreeIcon(0, colFolderClosed));
            il.Images.Add("folder_opened.png", RenderTreeIcon(1, colFolderOpen));
            il.Images.Add("file_any.png",      RenderTreeIcon(2, colFile));
            il.Images.Add("bin_unkn.png",      RenderTreeIcon(3, colBin));
            il.Images.Add("bin_archive.png",   RenderTreeIcon(4, colBin));
            il.Images.Add("bin_editable.png",  RenderTreeIcon(5, colTexture));
            il.Images.Add("image.png",         RenderTreeIcon(6, colTexture));
            il.Images.Add("anim.png",          RenderTreeIcon(7, colMotion));
            il.Images.Add("sound.png",         RenderTreeIcon(8, colSound));
            il.Images.Add("model.png",         RenderTreeIcon(9, colModel));
            il.Images.Add("localization.png",  RenderTreeIcon(10, colLoc));
            return il;
        }

        private static Bitmap RenderTreeIcon(int idx, Color col) {
            Bitmap bmp = new Bitmap(16, 16, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
            using (Graphics g = Graphics.FromImage(bmp)) {
                g.Clear(Color.Transparent);
                g.SmoothingMode = SmoothingMode.AntiAlias;
                using (var pen = new Pen(col, 1.35f))
                using (var thin = new Pen(col, 1.0f))
                using (var br = new SolidBrush(col))
                using (var fillSoft = new SolidBrush(Color.FromArgb(46, col))) {
                    switch (idx) {
                        case 0: { // Folder closed
                            PointF[] pts = {
                                new PointF(1.5f, 3.5f), new PointF(6.2f, 3.5f),
                                new PointF(7.8f, 5.2f), new PointF(14.2f, 5.2f),
                                new PointF(14.2f, 12.8f), new PointF(1.5f, 12.8f)
                            };
                            g.FillPolygon(fillSoft, pts);
                            g.DrawPolygon(pen, pts);
                            break;
                        }
                        case 1: { // Folder open
                            PointF[] back = {
                                new PointF(1.5f, 12.5f), new PointF(1.5f, 3.5f),
                                new PointF(6.0f, 3.5f), new PointF(7.5f, 5.0f),
                                new PointF(13.2f, 5.0f), new PointF(13.2f, 7.0f)
                            };
                            g.DrawLines(pen, back);
                            PointF[] front = {
                                new PointF(1.5f, 12.5f), new PointF(3.2f, 7.0f),
                                new PointF(14.5f, 7.0f), new PointF(12.8f, 12.5f)
                            };
                            g.FillPolygon(fillSoft, front);
                            g.DrawPolygon(pen, front);
                            break;
                        }
                        case 2: { // Generic file
                            PointF[] doc = {
                                new PointF(3.0f, 2.0f), new PointF(9.5f, 2.0f),
                                new PointF(13.0f, 5.5f), new PointF(13.0f, 14.0f),
                                new PointF(3.0f, 14.0f)
                            };
                            g.DrawPolygon(pen, doc);
                            g.DrawLines(thin, new[] { new PointF(9.5f, 2.0f), new PointF(9.5f, 5.5f), new PointF(13.0f, 5.5f) });
                            break;
                        }
                        case 3: // Bin unknown (hex grid)
                        case 4: // Bin archive (crate)
                        {
                            g.FillRectangle(fillSoft, 2.2f, 2.5f, 11.6f, 11.0f);
                            g.DrawRectangle(pen, 2.2f, 2.5f, 11.6f, 11.0f);
                            g.DrawLine(thin, 2.2f, 6.2f, 13.8f, 6.2f);
                            if (idx == 4) {
                                g.FillRectangle(br, 6.5f, 8.2f, 3.0f, 2.4f);
                            } else {
                                g.DrawLine(thin, 5.0f, 9.5f, 11.0f, 9.5f);
                            }
                            break;
                        }
                        case 5: { // Config / Editable bin
                            g.DrawRectangle(pen, 2.4f, 2.4f, 11.2f, 11.2f);
                            g.DrawLine(thin, 4.6f, 5.6f, 11.4f, 5.6f);
                            g.DrawLine(thin, 4.6f, 8.2f, 11.4f, 8.2f);
                            g.DrawLine(thin, 4.6f, 10.8f, 9.0f, 10.8f);
                            break;
                        }
                        case 6: { // Texture image frame
                            g.FillRectangle(fillSoft, 1.8f, 2.8f, 12.4f, 10.4f);
                            g.DrawRectangle(pen, 1.8f, 2.8f, 12.4f, 10.4f);
                            g.FillEllipse(br, 4.0f, 4.8f, 2.2f, 2.2f);
                            g.DrawLines(pen, new[] {
                                new PointF(2.4f, 12.4f), new PointF(6.2f, 8.4f),
                                new PointF(8.6f, 10.6f), new PointF(11.0f, 7.2f),
                                new PointF(13.8f, 12.4f)
                            });
                            break;
                        }
                        case 7: { // Motion keyframe diamond
                            PointF[] dia = {
                                new PointF(8.0f, 2.0f), new PointF(14.0f, 8.0f),
                                new PointF(8.0f, 14.0f), new PointF(2.0f, 8.0f)
                            };
                            g.FillPolygon(fillSoft, dia);
                            g.DrawPolygon(pen, dia);
                            g.FillRectangle(br, 6.8f, 6.8f, 2.4f, 2.4f);
                            break;
                        }
                        case 8: { // Sound waveform bars
                            g.DrawLine(pen, 2.5f, 6.5f, 2.5f, 9.5f);
                            g.DrawLine(pen, 5.2f, 4.0f, 5.2f, 12.0f);
                            g.DrawLine(pen, 8.0f, 2.2f, 8.0f, 13.8f);
                            g.DrawLine(pen, 10.8f, 4.6f, 10.8f, 11.4f);
                            g.DrawLine(pen, 13.5f, 6.8f, 13.5f, 9.2f);
                            break;
                        }
                        case 9: { // 3D Model isometric cube
                            PointF top = new PointF(8.0f, 1.8f);
                            PointF tl  = new PointF(2.4f, 4.8f);
                            PointF tr  = new PointF(13.6f, 4.8f);
                            PointF mid = new PointF(8.0f, 7.8f);
                            PointF bl  = new PointF(2.4f, 11.2f);
                            PointF brp = new PointF(13.6f, 11.2f);
                            PointF bot = new PointF(8.0f, 14.2f);
                            g.FillPolygon(fillSoft, new[] { top, tr, brp, bot, bl, tl });
                            g.DrawPolygon(pen, new[] { top, tr, brp, bot, bl, tl });
                            g.DrawLine(thin, tl, mid);
                            g.DrawLine(thin, tr, mid);
                            g.DrawLine(thin, mid, bot);
                            break;
                        }
                        case 10: { // Localization strings document
                            g.FillRectangle(fillSoft, 2.5f, 2.2f, 11.0f, 11.6f);
                            g.DrawRectangle(pen, 2.5f, 2.2f, 11.0f, 11.6f);
                            g.DrawLine(pen, 4.8f, 5.4f, 11.2f, 5.4f);
                            g.DrawLine(thin, 4.8f, 8.2f, 11.2f, 8.2f);
                            g.DrawLine(thin, 4.8f, 10.8f, 9.2f, 10.8f);
                            break;
                        }
                    }
                }
            }
            return bmp;
        }
    }
}
