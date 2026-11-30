using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;

namespace MetroEXControls {
    public static partial class MetroGameArtPack {
        private static readonly KeyValuePair<ModuleIconKind, string>[] sEmbeddedModuleStencilDefs = {
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.HelmetGasmask, "helmet_gasmask.png"),
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.HelmetCombat,  "helmet_combat.png"),
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.HatCap,        "hat_cap.png"),
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.FaceMask,      "face_mask.png"),
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.ArmorShield,   "armor_shield.png"),
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.Quiver,        "quiver.png"),
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.Arrow,         "arrow.png"),
            new KeyValuePair<ModuleIconKind, string>(ModuleIconKind.Flashlight,    "flashlight.png")
        };

        /// <summary>
        /// Returns a unified-palette, optically centered monochrome Metro stencil Bitmap for any of the
        /// 30 character/mutant module subgroups (or delegates WeaponAuto to ui_attachments.1024c).
        /// </summary>
        public static Bitmap TryGetModuleIcon(ModuleIconKind kind, string optionId, string displayName, int size, Color tint, bool shadow = true) {
            if (size < 12) size = 12;
            if (kind == ModuleIconKind.WeaponAuto) {
                return GetWeaponAttachmentIcon(optionId, displayName, size, tint, shadow);
            }
            lock (_sync) {
                EnsureStandaloneModuleMasksLoadedLocked();
                if (!_moduleMasks.TryGetValue(kind, out GrayMask mask) || mask == null) {
                    return null;
                }
                string key = "mod_" + ((int)kind) + "_" + size + "_" + tint.ToArgb() + "_" + (shadow ? "1" : "0");
                if (_renderedIcons.TryGetValue(key, out Bitmap cached)) {
                    return cached;
                }
                Bitmap bmp = RenderUnifiedModuleBitmap(mask, size, tint, shadow);
                _renderedIcons[key] = bmp;
                return bmp;
            }
        }

        private static void EnsureStandaloneModuleMasksLoadedLocked() {
            if (_standaloneModuleMasksLoaded) return;
            _standaloneModuleMasksLoaded = true;

            // 1. Load all 8 pre-baked V3 unified-palette embedded stencils (no external disk dependency!)
            Assembly asm = typeof(MetroGameArtPack).Assembly;
            string[] allResNames = null;
            try { allResNames = asm.GetManifestResourceNames(); } catch { }

            for (int i = 0; i < sEmbeddedModuleStencilDefs.Length; ++i) {
                ModuleIconKind kind = sEmbeddedModuleStencilDefs[i].Key;
                if (_moduleMasks.ContainsKey(kind)) continue;
                string fileName = sEmbeddedModuleStencilDefs[i].Value;
                GrayMask loaded = LoadEmbeddedStencilMask(asm, allResNames, fileName);
                if (loaded != null) {
                    _moduleMasks[kind] = loaded;
                }
            }

            // 2. Build all 13 unified-palette procedural Metro stencils (2x supersampled -> 128x128)
            SetModuleMaskIfMissing(ModuleIconKind.Goggles,        NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawGoggles512), false));
            SetModuleMaskIfMissing(ModuleIconKind.ArmorTorso,     NormalizeUnifiedModuleMask(BuildHumanArmorMask(), false));
            SetModuleMaskIfMissing(ModuleIconKind.ArmorLimb,      NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawArmorLimb512), false));
            SetModuleMaskIfMissing(ModuleIconKind.Backpack,       NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawBackpack512), false));
            SetModuleMaskIfMissing(ModuleIconKind.OxygenTank,     NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawOxygenTank512), false));
            SetModuleMaskIfMissing(ModuleIconKind.Radio,          NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawRadio512), false));
            SetModuleMaskIfMissing(ModuleIconKind.Holster,        NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawHolster512), false));
            SetModuleMaskIfMissing(ModuleIconKind.FlaskCanteen,   NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawFlaskCanteen512), false));
            SetModuleMaskIfMissing(ModuleIconKind.MapCase,        NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawMapCase512), false));
            SetModuleMaskIfMissing(ModuleIconKind.ToolGear,       NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawToolGear512), false));
            SetModuleMaskIfMissing(ModuleIconKind.PouchBag,       NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawPouchBag512), false));
            SetModuleMaskIfMissing(ModuleIconKind.MutantCarapace, NormalizeUnifiedModuleMask(BuildMutantArmorMask(), false));
            SetModuleMaskIfMissing(ModuleIconKind.MutantOrganic,  NormalizeUnifiedModuleMask(BuildSupersampledStencil(DrawMutantOrganic512), false));
        }

        private static void SetModuleMaskIfMissing(ModuleIconKind kind, GrayMask mask) {
            if (mask != null && !_moduleMasks.ContainsKey(kind)) {
                _moduleMasks[kind] = mask;
            }
        }

        /// <summary>
        /// Extracts all 9 official Metro 2033 Redux equipment sprites from ui_equipment_2.1024c
        /// using verified tight connected-component rects (zero corner/edge bleed!) and lifts them
        /// through the exact V3 unified palette normalization so every icon matches identical brightness.
        /// </summary>
        private static void LoadAtlasModuleMasksLocked(Bitmap uiEquipment2) {
            if (uiEquipment2 == null || uiEquipment2.Width < 256 || uiEquipment2.Height < 256) return;
            int w = uiEquipment2.Width, h = uiEquipment2.Height;
            double areaScale = (w / 1024.0) * (h / 1024.0);
            int min50 = Math.Max(6, (int)Math.Round(50.0 * areaScale));
            int min45 = Math.Max(5, (int)Math.Round(45.0 * areaScale));
            int min30 = Math.Max(4, (int)Math.Round(30.0 * areaScale));

            _moduleMasks[ModuleIconKind.Gasmask]       = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 375, 256, 84, 90), min50), true);
            _moduleMasks[ModuleIconKind.NightVision]   = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 204, 353, 97, 73), min50), true);
            _moduleMasks[ModuleIconKind.GasmaskFilter] = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 463, 266, 65, 73), min50), true);
            _moduleMasks[ModuleIconKind.Medkit]        = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 648, 182, 78, 80), min45), true);
            _moduleMasks[ModuleIconKind.KnifeMelee]    = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 88,  454, 69, 98), min45), true);
            _moduleMasks[ModuleIconKind.AmmoBandolier] = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 7,   90,  93, 96), min30), true);
            _moduleMasks[ModuleIconKind.GrenadeBelt]   = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 2,   454, 84, 97), min45), true);
            _moduleMasks[ModuleIconKind.Lighter]       = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 574, 1,   53, 93), min30), true);
            _moduleMasks[ModuleIconKind.Dynamo]        = NormalizeUnifiedModuleMask(ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 511, 2,   56, 90), min30), true);
        }

        private static GrayMask LoadEmbeddedStencilMask(Assembly asm, string[] allResNames, string fileName) {
            if (asm == null || string.IsNullOrEmpty(fileName)) return null;
            string exact = "MetroEXControls.resources.icons." + fileName;
            string resName = exact;
            Stream stream = null;
            try {
                stream = asm.GetManifestResourceStream(exact);
                if (stream == null && allResNames != null) {
                    string suffix = "." + fileName;
                    for (int i = 0; i < allResNames.Length; ++i) {
                        if (allResNames[i].EndsWith(suffix, StringComparison.OrdinalIgnoreCase)) {
                            resName = allResNames[i];
                            stream = asm.GetManifestResourceStream(resName);
                            break;
                        }
                    }
                }
                if (stream == null) return null;
                using (stream)
                using (Bitmap bmp = new Bitmap(stream)) {
                    byte[] bgra = ReadBgraRect(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                    byte[] data = new byte[bmp.Width * bmp.Height];
                    for (int i = 0, p = 3; i < data.Length; ++i, p += 4) {
                        data[i] = bgra[p];
                    }
                    return new GrayMask(bmp.Width, bmp.Height, data, false);
                }
            } catch {
                return null;
            }
        }

        /// <summary>
        /// Extracts alpha channel from a tight atlas rectangle and removes isolated micro-speckle
        /// connected components (&lt; minCompPx) so neighboring sprites never bleed into corners.
        /// </summary>
        private static GrayMask ExtractCleanComponentMask(Bitmap bmp, Rectangle rc, int minCompPx) {
            byte[] bgra = ReadBgraRect(bmp, rc);
            int w = rc.Width, h = rc.Height;
            byte[] src = new byte[w * h];
            for (int i = 0, p = 3; i < src.Length; ++i, p += 4) {
                src[i] = bgra[p];
            }
            if (minCompPx <= 1) {
                return new GrayMask(w, h, src, false);
            }

            bool[] vis = new bool[w * h];
            int[] qx = new int[w * h];
            int[] qy = new int[w * h];
            int[] comp = new int[w * h];

            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    int idx0 = y * w + x;
                    if (vis[idx0] || src[idx0] <= 20) continue;

                    int head = 0, tail = 0, count = 0;
                    vis[idx0] = true;
                    qx[tail] = x; qy[tail] = y; tail++;
                    while (head < tail) {
                        int cx = qx[head], cy = qy[head];
                        head++;
                        int ci = cy * w + cx;
                        comp[count++] = ci;
                        for (int dy = -1; dy <= 1; ++dy) {
                            int ny = cy + dy;
                            if (ny < 0 || ny >= h) continue;
                            for (int dx = -1; dx <= 1; ++dx) {
                                if (dx == 0 && dy == 0) continue;
                                int nx = cx + dx;
                                if (nx < 0 || nx >= w) continue;
                                int ni = ny * w + nx;
                                if (!vis[ni] && src[ni] > 20) {
                                    vis[ni] = true;
                                    qx[tail] = nx; qy[tail] = ny; tail++;
                                }
                            }
                        }
                    }
                    if (count < minCompPx) {
                        for (int k = 0; k < count; ++k) {
                            src[comp[k]] = 0;
                        }
                    }
                }
            }
            return new GrayMask(w, h, src, false);
        }

        /// <summary>
        /// V3 Unified Color/Brightness Normalization: lifts dark semi-transparent grunge sprites from
        /// ui_equipment_2.1024c (p55 -> 252) and normalizes procedural stencils to the exact same
        /// luminous body curve + subtle 12% unified tactical patina so all 30 icons share ONE palette.
        /// </summary>
        private static GrayMask NormalizeUnifiedModuleMask(GrayMask mask, bool isAtlasGrunge) {
            if (mask == null || mask.Width <= 0 || mask.Height <= 0) return mask;
            int w = mask.Width, h = mask.Height;
            byte[] dst = new byte[w * h];

            if (isAtlasGrunge) {
                int[] hist = new int[256];
                int nzCount = 0;
                for (int i = 0; i < mask.Data.Length; ++i) {
                    byte v = mask.Data[i];
                    if (v > 20) {
                        hist[v]++;
                        nzCount++;
                    }
                }
                if (nzCount == 0) return new GrayMask(w, h, dst, false);

                int targetIdx = (int)(nzCount * 0.55);
                int acc = 0, p55 = 255;
                for (int v = 21; v < 256; ++v) {
                    acc += hist[v];
                    if (acc >= targetIdx) { p55 = v; break; }
                }
                if (p55 < 90) p55 = 90;

                const int lo = 26;
                double span = Math.Max(20.0, p55 - lo);
                byte[] lut = new byte[256];
                for (int v = 0; v < 256; ++v) {
                    if (v <= lo) {
                        lut[v] = 0;
                    } else {
                        double t = Math.Min(1.0, (v - lo) / span);
                        int o = (int)Math.Round(255.0 * Math.Pow(t, 0.52));
                        lut[v] = (byte)(o > 255 ? 255 : (o < 0 ? 0 : o));
                    }
                }
                for (int i = 0; i < mask.Data.Length; ++i) {
                    dst[i] = lut[mask.Data[i]];
                }
            } else {
                byte[] lut = new byte[256];
                for (int v = 0; v < 256; ++v) {
                    if (v <= 18) {
                        lut[v] = 0;
                    } else if (v >= 210) {
                        lut[v] = 255;
                    } else {
                        double t = (v - 18) / (210.0 - 18.0);
                        int o = (int)Math.Round(255.0 * Math.Pow(t, 0.72));
                        lut[v] = (byte)(o > 255 ? 255 : o);
                    }
                }
                for (int i = 0; i < mask.Data.Length; ++i) {
                    dst[i] = lut[mask.Data[i]];
                }
            }

            // Apply gentle identical 12% tactile patina (224..255) when ui_inventory wear mask is present
            if (_wearMask != null && _wearMask.Width > 0 && _wearMask.Height > 0) {
                int ww = _wearMask.Width, wh = _wearMask.Height;
                for (int y = 0; y < h; ++y) {
                    int wy = (y * wh) / h;
                    int wRow = wy * ww;
                    int dRow = y * w;
                    for (int x = 0; x < w; ++x) {
                        int wx = (x * ww) / w;
                        int wv = _wearMask.Data[wRow + wx];
                        int factor = 224 + (wv * 31) / 255;
                        dst[dRow + x] = (byte)((dst[dRow + x] * factor) / 255);
                    }
                }
            }

            return new GrayMask(w, h, dst, false);
        }

        /// <summary>
        /// Renders a V3 unified module GrayMask into a razor-sharp, optically dead-centered Bitmap
        /// (tight alpha &gt; 20 trim + 25% center-of-mass optical balance clamped inside padding).
        /// </summary>
        private static Bitmap RenderUnifiedModuleBitmap(GrayMask mask, int size, Color tint, bool shadow) {
            int x0 = mask.Width, y0 = mask.Height, x1 = -1, y1 = -1;
            for (int y = 0; y < mask.Height; ++y) {
                int row = y * mask.Width;
                for (int x = 0; x < mask.Width; ++x) {
                    if (mask.Data[row + x] > 20) {
                        if (x < x0) x0 = x;
                        if (x > x1) x1 = x;
                        if (y < y0) y0 = y;
                        if (y > y1) y1 = y;
                    }
                }
            }
            if (x1 < x0 || y1 < y0) {
                return new Bitmap(size, size, PixelFormat.Format32bppArgb);
            }

            int bw = x1 - x0 + 1;
            int bh = y1 - y0 + 1;
            int pad = (size >= 24) ? 2 : 1;
            int shadowRoom = shadow ? 1 : 0;
            int avail = Math.Max(4, size - pad * 2 - shadowRoom);
            double sc = Math.Min(avail / (double)bw, avail / (double)bh);
            int dw = Math.Max(1, (int)Math.Round(bw * sc));
            int dh = Math.Max(1, (int)Math.Round(bh * sc));

            // Compute alpha-weighted optical center of mass inside trimmed bbox for dead-center visual feel
            double sumW = 0.0, sumX = 0.0, sumY = 0.0;
            for (int y = y0; y <= y1; ++y) {
                int row = y * mask.Width;
                for (int x = x0; x <= x1; ++x) {
                    byte v = mask.Data[row + x];
                    if (v > 20) {
                        sumW += v;
                        sumX += (x - x0) * v;
                        sumY += (y - y0) * v;
                    }
                }
            }

            double ox = (size - dw) * 0.5;
            double oy = (size - dh - shadowRoom) * 0.5;
            if (sumW > 0.0) {
                double comX = (sumX / sumW) * sc;
                double comY = (sumY / sumW) * sc;
                double nudgeX = ((dw - 1) * 0.5 - comX) * 0.25;
                double nudgeY = ((dh - 1) * 0.5 - comY) * 0.25;
                double minX = Math.Max(1.0, pad - 1.0);
                double maxX = Math.Max(minX, size - dw - minX);
                double minY = Math.Max(1.0, pad - 1.0);
                double maxY = Math.Max(minY, size - dh - shadowRoom - minY);
                ox = Math.Max(minX, Math.Min(maxX, ox + nudgeX));
                oy = Math.Max(minY, Math.Min(maxY, oy + nudgeY));
            }

            int dstX = (int)Math.Round(ox);
            int dstY = (int)Math.Round(oy);

            byte[] scaledAlpha = new byte[size * size];
            using (Bitmap cropBmp = new Bitmap(bw, bh, PixelFormat.Format32bppArgb))
            using (Bitmap resBmp = new Bitmap(size, size, PixelFormat.Format32bppArgb)) {
                BitmapData cbd = cropBmp.LockBits(new Rectangle(0, 0, bw, bh), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
                try {
                    byte[] rowBuf = new byte[bw * 4];
                    for (int y = 0; y < bh; ++y) {
                        int mRow = (y0 + y) * mask.Width + x0;
                        for (int x = 0; x < bw; ++x) {
                            byte v = mask.Data[mRow + x];
                            int dp = x * 4;
                            rowBuf[dp + 0] = v;
                            rowBuf[dp + 1] = v;
                            rowBuf[dp + 2] = v;
                            rowBuf[dp + 3] = v;
                        }
                        Marshal.Copy(rowBuf, 0, IntPtr.Add(cbd.Scan0, y * cbd.Stride), rowBuf.Length);
                    }
                } finally {
                    cropBmp.UnlockBits(cbd);
                }

                using (Graphics g = Graphics.FromImage(resBmp)) {
                    g.Clear(Color.Transparent);
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    using (var ia = new ImageAttributes()) {
                        ia.SetWrapMode(WrapMode.TileFlipXY);
                        g.DrawImage(cropBmp, new Rectangle(dstX, dstY, dw, dh), 0, 0, bw, bh, GraphicsUnit.Pixel, ia);
                    }
                }

                byte[] resBgra = ReadBgraRect(resBmp, new Rectangle(0, 0, size, size));
                for (int i = 0, p = 3; i < scaledAlpha.Length; ++i, p += 4) {
                    scaledAlpha[i] = resBgra[p];
                }
            }

            // Mild crispness unsharp pass (gentle so V3 unified luminance stays untouched!)
            byte[] sharp = new byte[size * size];
            for (int y = 0; y < size; ++y) {
                int yPrev = Math.Max(0, y - 1) * size;
                int yCurr = y * size;
                int yNext = Math.Min(size - 1, y + 1) * size;
                for (int x = 0; x < size; ++x) {
                    int xPrev = Math.Max(0, x - 1);
                    int xNext = Math.Min(size - 1, x + 1);
                    int c = scaledAlpha[yCurr + x];
                    int blur = (scaledAlpha[yPrev + xPrev] + scaledAlpha[yPrev + x] * 2 + scaledAlpha[yPrev + xNext]
                              + scaledAlpha[yCurr + xPrev] * 2 + c * 4 + scaledAlpha[yCurr + xNext] * 2
                              + scaledAlpha[yNext + xPrev] + scaledAlpha[yNext + x] * 2 + scaledAlpha[yNext + xNext]) >> 4;
                    int v = c + ((c - blur) * 5) / 10;
                    sharp[yCurr + x] = (byte)(v < 0 ? 0 : (v > 255 ? 255 : v));
                }
            }

            Bitmap outBmp = new Bitmap(size, size, PixelFormat.Format32bppArgb);
            BitmapData obd = outBmp.LockBits(new Rectangle(0, 0, size, size), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            try {
                byte[] row = new byte[size * 4];
                byte tr = tint.R, tg = tint.G, tb = tint.B;
                for (int y = 0; y < size; ++y) {
                    int sRow = y * size;
                    int prevRow = (y > 0) ? (y - 1) * size : -1;
                    for (int x = 0; x < size; ++x) {
                        int fa = sharp[sRow + x];
                        int sa = (shadow && prevRow >= 0) ? (sharp[prevRow + x] * 44) / 100 : 0;
                        int dp = x * 4;
                        if (fa == 0 && sa == 0) {
                            row[dp] = 0; row[dp + 1] = 0; row[dp + 2] = 0; row[dp + 3] = 0;
                        } else if (sa == 0) {
                            row[dp] = tb; row[dp + 1] = tg; row[dp + 2] = tr; row[dp + 3] = (byte)fa;
                        } else {
                            int invFa = 255 - fa;
                            int outA = fa + (sa * invFa) / 255;
                            if (outA <= 0) {
                                row[dp] = 0; row[dp + 1] = 0; row[dp + 2] = 0; row[dp + 3] = 0;
                            } else {
                                row[dp + 0] = (byte)((tb * fa) / outA);
                                row[dp + 1] = (byte)((tg * fa) / outA);
                                row[dp + 2] = (byte)((tr * fa) / outA);
                                row[dp + 3] = (byte)(outA > 255 ? 255 : outA);
                            }
                        }
                    }
                    Marshal.Copy(row, 0, IntPtr.Add(obd.Scan0, y * obd.Stride), row.Length);
                }
            } finally {
                outBmp.UnlockBits(obd);
            }
            return outBmp;
        }

        // =========================================================================
        // 11 Custom Supersampled 128x128 Metro Stencil Builders (512-space coords)
        // Exact match to approved V3 visual gallery!
        // =========================================================================

        private static GrayMask BuildSupersampledStencil(Action<Graphics, Brush, Brush> drawAction) {
            const int Hi = 256;
            const int Out = 128;
            using (Bitmap hiBmp = new Bitmap(Hi, Hi, PixelFormat.Format32bppArgb))
            using (Bitmap outBmp = new Bitmap(Out, Out, PixelFormat.Format32bppArgb)) {
                using (Graphics g = Graphics.FromImage(hiBmp)) {
                    g.Clear(Color.Transparent);
                    g.SmoothingMode = SmoothingMode.AntiAlias;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    g.ScaleTransform(Hi / 512.0f, Hi / 512.0f);
                    using (var white = new SolidBrush(Color.White))
                    using (var clear = new SolidBrush(Color.Transparent)) {
                        drawAction(g, white, clear);
                    }
                }
                using (Graphics g2 = Graphics.FromImage(outBmp)) {
                    g2.Clear(Color.Transparent);
                    g2.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g2.SmoothingMode = SmoothingMode.HighQuality;
                    g2.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    g2.DrawImage(hiBmp, 0, 0, Out, Out);
                }
                return ExtractChannelMask(outBmp, new Rectangle(0, 0, Out, Out), 3, false);
            }
        }

        private static void FillRoundRect(Graphics g, Brush br, float x, float y, float w, float h, float r) {
            float rad = Math.Min(r, Math.Min(w, h) * 0.5f);
            using (var path = CreateRoundedRect(new RectangleF(x, y, w, h), rad)) {
                g.FillPath(br, path);
            }
        }

        private static void DrawGoggles512(Graphics g, Brush white, Brush clear) {
            FillRoundRect(g, white, 24, 196, 464, 100, 22);
            FillRoundRect(g, white, 54, 146, 186, 208, 64);
            FillRoundRect(g, white, 272, 146, 186, 208, 64);
            g.FillPolygon(white, new[] { new PointF(220, 178), new PointF(292, 178), new PointF(274, 264), new PointF(238, 264) });
            g.CompositingMode = CompositingMode.SourceCopy;
            FillRoundRect(g, clear, 84, 176, 128, 146, 46);
            FillRoundRect(g, clear, 300, 176, 128, 146, 46);
            g.FillPie(clear, 216, 250, 80, 116, 180, 180);
            g.CompositingMode = CompositingMode.SourceOver;
            g.FillPolygon(white, new[] { new PointF(112, 204), new PointF(144, 204), new PointF(112, 256), new PointF(98, 240) });
            g.FillPolygon(white, new[] { new PointF(328, 204), new PointF(360, 204), new PointF(328, 256), new PointF(314, 240) });
        }

        private static void DrawArmorLimb512(Graphics g, Brush white, Brush clear) {
            g.FillPolygon(white, new[] {
                new PointF(100, 102), new PointF(178, 56), new PointF(334, 56), new PointF(412, 102),
                new PointF(438, 212), new PointF(398, 364), new PointF(314, 444), new PointF(198, 444),
                new PointF(114, 364), new PointF(74, 212)
            });
            FillRoundRect(g, white, 38, 244, 78, 50, 12);
            FillRoundRect(g, white, 396, 244, 78, 50, 12);
            g.CompositingMode = CompositingMode.SourceCopy;
            using (var cutPen = new Pen(Color.Transparent, 22f) { LineJoin = LineJoin.Round }) {
                g.DrawLines(cutPen, new[] { new PointF(84, 196), new PointF(256, 168), new PointF(428, 196) });
                g.DrawLines(cutPen, new[] { new PointF(108, 314), new PointF(256, 288), new PointF(404, 314) });
            }
            PointF[] rivets = {
                new PointF(156, 120), new PointF(256, 108), new PointF(356, 120),
                new PointF(156, 246), new PointF(356, 246), new PointF(196, 374), new PointF(316, 374)
            };
            for (int i = 0; i < rivets.Length; ++i) {
                g.FillEllipse(clear, rivets[i].X - 14, rivets[i].Y - 14, 28, 28);
            }
            g.FillPolygon(clear, new[] { new PointF(192, 214), new PointF(320, 214), new PointF(306, 266), new PointF(206, 266) });
            g.CompositingMode = CompositingMode.SourceOver;
            g.FillPolygon(white, new[] { new PointF(208, 226), new PointF(304, 226), new PointF(294, 254), new PointF(218, 254) });
        }

        private static void DrawBackpack512(Graphics g, Brush white, Brush clear) {
            using (var handlePen = new Pen(Color.White, 26f) { StartCap = LineCap.Round, EndCap = LineCap.Round }) {
                g.DrawArc(handlePen, 190, 26, 132, 102, 180, 180);
            }
            FillRoundRect(g, white, 46, 214, 62, 198, 20);
            FillRoundRect(g, white, 404, 214, 62, 198, 20);
            FillRoundRect(g, white, 104, 86, 304, 378, 46);
            g.CompositingMode = CompositingMode.SourceCopy;
            using (var flapPen = new Pen(Color.Transparent, 18f)) {
                g.DrawArc(flapPen, 94, 120, 324, 130, 15, 150);
            }
            FillRoundRect(g, clear, 168, 186, 38, 72, 8);
            FillRoundRect(g, clear, 306, 186, 38, 72, 8);
            FillRoundRect(g, clear, 144, 304, 224, 120, 22);
            g.FillRectangle(clear, 94, 212, 16, 202);
            g.FillRectangle(clear, 402, 212, 16, 202);
            g.CompositingMode = CompositingMode.SourceOver;
            g.FillRectangle(white, 176, 208, 22, 28);
            g.FillRectangle(white, 314, 208, 22, 28);
            FillRoundRect(g, white, 160, 320, 192, 88, 14);
            g.CompositingMode = CompositingMode.SourceCopy;
            using (var zipPen = new Pen(Color.Transparent, 12f)) {
                g.DrawLine(zipPen, 176, 348, 336, 348);
            }
        }

        private static void DrawOxygenTank512(Graphics g, Brush white, Brush clear) {
            FillRoundRect(g, white, 188, 30, 136, 32, 12);
            g.FillRectangle(white, 238, 56, 36, 62);
            g.FillRectangle(white, 270, 74, 58, 24);
            g.FillEllipse(white, 316, 46, 80, 80);
            FillRoundRect(g, white, 208, 106, 96, 38, 10);
            FillRoundRect(g, white, 140, 134, 232, 340, 86);
            FillRoundRect(g, white, 132, 424, 248, 52, 14);
            g.FillRectangle(white, 114, 212, 28, 26);
            g.FillRectangle(white, 370, 212, 28, 26);
            g.CompositingMode = CompositingMode.SourceCopy;
            g.FillEllipse(clear, 334, 64, 44, 44);
            g.FillRectangle(clear, 136, 214, 240, 22);
            g.FillRectangle(clear, 136, 364, 240, 22);
            FillRoundRect(g, clear, 182, 266, 32, 68, 12);
            g.CompositingMode = CompositingMode.SourceOver;
            using (var needlePen = new Pen(Color.White, 10f) { StartCap = LineCap.Round, EndCap = LineCap.Round }) {
                g.DrawLine(needlePen, 356, 86, 372, 70);
            }
        }

        private static void DrawRadio512(Graphics g, Brush white, Brush clear) {
            using (var antPen = new Pen(Color.White, 22f))
            using (var sigPen = new Pen(Color.White, 14f) { StartCap = LineCap.Round, EndCap = LineCap.Round }) {
                g.DrawLine(antPen, 162, 36, 162, 160);
                g.DrawArc(sigPen, 196, 24, 80, 80, 300, 120);
                g.DrawArc(sigPen, 218, 8, 108, 112, 300, 120);
            }
            g.FillEllipse(white, 142, 18, 40, 40);
            FillRoundRect(g, white, 270, 118, 44, 42, 8);
            FillRoundRect(g, white, 332, 118, 44, 42, 8);
            FillRoundRect(g, white, 114, 152, 284, 320, 26);
            g.CompositingMode = CompositingMode.SourceCopy;
            FillRoundRect(g, clear, 152, 190, 208, 66, 10);
            for (int y = 294; y <= 402; y += 36) {
                FillRoundRect(g, clear, 156, y, 200, 18, 6);
            }
            g.CompositingMode = CompositingMode.SourceOver;
            using (var barPen = new Pen(Color.White, 12f)) {
                g.DrawLine(barPen, 174, 224, 274, 224);
            }
        }

        private static void DrawHolster512(Graphics g, Brush white, Brush clear) {
            g.FillPolygon(white, new[] {
                new PointF(64, 118), new PointF(218, 48), new PointF(262, 86),
                new PointF(236, 152), new PointF(144, 188), new PointF(82, 168)
            });
            FillRoundRect(g, white, 304, 90, 120, 114, 18);
            g.FillPolygon(white, new[] {
                new PointF(134, 164), new PointF(344, 154), new PointF(358, 286),
                new PointF(310, 464), new PointF(208, 464), new PointF(160, 294)
            });
            g.CompositingMode = CompositingMode.SourceCopy;
            g.FillPolygon(clear, new[] { new PointF(104, 118), new PointF(192, 80), new PointF(212, 112), new PointF(126, 150) });
            FillRoundRect(g, clear, 336, 120, 56, 54, 8);
            using (var strapPen = new Pen(Color.Transparent, 20f))
            using (var stitchPen = new Pen(Color.Transparent, 14f)) {
                g.DrawLine(strapPen, 134, 206, 346, 200);
                g.DrawLine(stitchPen, 212, 306, 236, 440);
                g.DrawLine(stitchPen, 304, 302, 284, 440);
            }
            g.FillEllipse(clear, 224, 230, 48, 48);
            g.CompositingMode = CompositingMode.SourceOver;
            g.FillEllipse(white, 238, 244, 20, 20);
        }

        private static void DrawFlaskCanteen512(Graphics g, Brush white, Brush clear) {
            FillRoundRect(g, white, 200, 30, 112, 62, 12);
            g.FillRectangle(white, 222, 92, 68, 48);
            using (var chainPen = new Pen(Color.White, 14f)) {
                g.DrawArc(chainPen, 274, 62, 92, 96, 290, 155);
            }
            g.FillEllipse(white, 80, 140, 352, 328);
            FillRoundRect(g, white, 118, 386, 276, 80, 24);
            FillRoundRect(g, white, 54, 232, 42, 70, 10);
            FillRoundRect(g, white, 416, 232, 42, 70, 10);
            g.CompositingMode = CompositingMode.SourceCopy;
            g.FillRectangle(clear, 76, 456, 360, 40);
            g.FillRectangle(clear, 196, 88, 120, 14);
            using (var ribPen = new Pen(Color.Transparent, 8f))
            using (var rimPen = new Pen(Color.Transparent, 18f))
            using (var shinePen = new Pen(Color.Transparent, 20f) { StartCap = LineCap.Round, EndCap = LineCap.Round }) {
                g.DrawLine(ribPen, 224, 38, 224, 84);
                g.DrawLine(ribPen, 256, 38, 256, 84);
                g.DrawLine(ribPen, 288, 38, 288, 84);
                g.DrawLine(rimPen, 92, 354, 420, 354);
                g.DrawArc(shinePen, 124, 174, 264, 170, 195, 60);
            }
        }

        private static void DrawMapCase512(Graphics g, Brush white, Brush clear) {
            FillRoundRect(g, white, 122, 34, 56, 74, 14);
            FillRoundRect(g, white, 334, 34, 56, 74, 14);
            FillRoundRect(g, white, 94, 88, 324, 378, 24);
            g.CompositingMode = CompositingMode.SourceCopy;
            FillRoundRect(g, clear, 138, 50, 24, 42, 6);
            FillRoundRect(g, clear, 350, 50, 24, 42, 6);
            using (var flapPen = new Pen(Color.Transparent, 20f) { LineJoin = LineJoin.Miter })
            using (var linePen = new Pen(Color.Transparent, 12f)) {
                g.DrawLines(flapPen, new[] { new PointF(98, 164), new PointF(256, 264), new PointF(414, 164) });
                g.DrawLine(linePen, 140, 378, 372, 378);
                g.DrawLine(linePen, 140, 418, 296, 418);
            }
            FillRoundRect(g, clear, 226, 224, 60, 112, 12);
            g.CompositingMode = CompositingMode.SourceOver;
            FillRoundRect(g, white, 240, 240, 32, 80, 6);
            g.CompositingMode = CompositingMode.SourceCopy;
            g.FillRectangle(clear, 246, 274, 20, 20);
        }

        private static void DrawToolGear512(Graphics g, Brush white, Brush clear) {
            FillRoundRect(g, white, 226, 28, 60, 218, 24);
            FillRoundRect(g, white, 206, 212, 100, 46, 10);
            g.FillPolygon(white, new[] {
                new PointF(126, 246), new PointF(386, 246), new PointF(386, 386),
                new PointF(256, 480), new PointF(126, 386)
            });
            g.CompositingMode = CompositingMode.SourceCopy;
            g.FillRectangle(clear, 204, 206, 104, 16);
            g.FillRectangle(clear, 198, 248, 116, 16);
            g.FillEllipse(clear, 242, 282, 28, 28);
            g.FillEllipse(clear, 242, 330, 28, 28);
            using (var bevelPen = new Pen(Color.Transparent, 12f) { LineJoin = LineJoin.Round }) {
                g.DrawLines(bevelPen, new[] { new PointF(166, 278), new PointF(166, 376), new PointF(256, 440) });
                g.DrawLines(bevelPen, new[] { new PointF(346, 278), new PointF(346, 376), new PointF(256, 440) });
            }
        }

        private static void DrawPouchBag512(Graphics g, Brush white, Brush clear) {
            FillRoundRect(g, white, 128, 56, 62, 70, 12);
            FillRoundRect(g, white, 322, 56, 62, 70, 12);
            FillRoundRect(g, white, 54, 112, 404, 322, 34);
            FillRoundRect(g, white, 46, 112, 420, 136, 30);
            g.CompositingMode = CompositingMode.SourceCopy;
            g.FillRectangle(clear, 144, 72, 30, 36);
            g.FillRectangle(clear, 338, 72, 30, 36);
            using (var seamPen = new Pen(Color.Transparent, 20f))
            using (var divPen = new Pen(Color.Transparent, 14f)) {
                g.DrawLine(seamPen, 54, 248, 458, 248);
                g.DrawLine(divPen, 256, 258, 256, 412);
            }
            FillRoundRect(g, clear, 134, 186, 48, 140, 10);
            FillRoundRect(g, clear, 330, 186, 48, 140, 10);
            g.CompositingMode = CompositingMode.SourceOver;
            FillRoundRect(g, white, 146, 200, 24, 112, 6);
            FillRoundRect(g, white, 342, 200, 24, 112, 6);
            g.CompositingMode = CompositingMode.SourceCopy;
            g.FillRectangle(clear, 148, 250, 20, 22);
            g.FillRectangle(clear, 344, 250, 20, 22);
        }

        private static void DrawMutantOrganic512(Graphics g, Brush white, Brush clear) {
            g.FillPolygon(white, new[] {
                new PointF(68, 408), new PointF(116, 178), new PointF(186, 74), new PointF(206, 162),
                new PointF(272, 60), new PointF(292, 164), new PointF(366, 98), new PointF(368, 212),
                new PointF(446, 184), new PointF(424, 346), new PointF(452, 412)
            });
            g.CompositingMode = CompositingMode.SourceCopy;
            using (var arcPen = new Pen(Color.Transparent, 22f))
            using (var rayPen = new Pen(Color.Transparent, 16f) { StartCap = LineCap.Round, EndCap = LineCap.Round })
            using (var rayPen2 = new Pen(Color.Transparent, 14f) { StartCap = LineCap.Round, EndCap = LineCap.Round }) {
                g.DrawArc(arcPen, 48, 360, 422, 150, 190, 160);
                g.DrawLine(rayPen, 162, 390, 188, 128);
                g.DrawLine(rayPen, 244, 386, 274, 114);
                g.DrawLine(rayPen, 326, 386, 360, 148);
                g.DrawLine(rayPen2, 388, 386, 426, 224);
            }
        }
    }
}
