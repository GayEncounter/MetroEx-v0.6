using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

namespace MetroEXControls {
    /// <summary>
    /// Dynamic runtime art cache extracted from the user's opened Metro VFX archive.
    /// Zero game assets are bundled in the binary; everything is loaded from VFS on archive open
    /// and automatically falls back to procedural vector MetroIcons when no archive is loaded or disabled.
    /// All UI icons pass through ONE unified monochrome Metro 2033 Redux stencil pipeline so icons
    /// from different Metro atlases share identical brightness, crispness, hairline stencil wear, and palette.
    /// </summary>
    public static partial class MetroGameArtPack {
        private sealed class GrayMask {
            public readonly int Width;
            public readonly int Height;
            public readonly byte[] Data;
            public readonly bool ApplyWear;

            public GrayMask(int w, int h, byte[] data, bool applyWear) {
                Width = w;
                Height = h;
                Data = data;
                ApplyWear = applyWear;
            }
        }

        private static readonly object _sync = new object();

        // User-toggleable switches persisted in settings.mex
        private static bool _enabled = true;
        private static bool _nixieEnabled = true;

        // Loaded atlas status
        private static int _loadedAtlasCount = 0;
        private static bool _hasAnyIconMask = false;

        // Shared surface textures / hero art
        private static GrayMask _wearMask;
        private static Bitmap _steelHeader;
        private static Bitmap _radioTerminal;
        private static Bitmap _logoM;
        private static Bitmap _mapWatermark;
        private static Bitmap _saveIconSource;
        private static readonly Dictionary<int, Bitmap> _logoMScaled = new Dictionary<int, Bitmap>();
        private static readonly Dictionary<string, Bitmap> _renderedSaveIcons = new Dictionary<string, Bitmap>();
        private static readonly Dictionary<char, Bitmap> _nixieGlyphs = new Dictionary<char, Bitmap>();

        // Pre-extracted icon & weapon attachment masks
        private static readonly Dictionary<MetroIconKind, GrayMask> _iconMasks = new Dictionary<MetroIconKind, GrayMask>();
        private static readonly Dictionary<string, GrayMask> _weaponMasks = new Dictionary<string, GrayMask>(StringComparer.OrdinalIgnoreCase);
        private static readonly Dictionary<ModuleIconKind, GrayMask> _moduleMasks = new Dictionary<ModuleIconKind, GrayMask>();
        private static bool _standaloneModuleMasksLoaded = false;

        // Rendered bitmap caches
        private static readonly Dictionary<string, Bitmap> _renderedIcons = new Dictionary<string, Bitmap>();
        private static readonly Dictionary<string, Bitmap> _renderedNixie = new Dictionary<string, Bitmap>();
        private static readonly Queue<string> _renderedNixieOrder = new Queue<string>();
        // Retired bitmaps deferred until after UI controls rebind their .Image references
        private static readonly List<Bitmap> _retired = new List<Bitmap>();

        private static readonly byte[] _alphaGammaLut = BuildAlphaGammaLut(0.58, 1.24);

        // Exact 5x6 grid coordinates (col, row) inside ui_attachments.1024c
        private static readonly KeyValuePair<string, Point>[] sWeaponGridDefs = {
            new KeyValuePair<string, Point>("collimator",  new Point(0, 0)),
            new KeyValuePair<string, Point>("muzzle",      new Point(1, 0)),
            new KeyValuePair<string, Point>("barrel_vent", new Point(2, 0)),
            new KeyValuePair<string, Point>("optics_2x",   new Point(0, 1)),
            new KeyValuePair<string, Point>("barrel_long", new Point(1, 1)),
            new KeyValuePair<string, Point>("battery_mod", new Point(2, 1)),
            new KeyValuePair<string, Point>("stock",       new Point(3, 1)),
            new KeyValuePair<string, Point>("laser",       new Point(4, 1)),
            new KeyValuePair<string, Point>("optics_4x",   new Point(0, 2)),
            new KeyValuePair<string, Point>("quadbarrel",  new Point(1, 2)),
            new KeyValuePair<string, Point>("nvg_scope",   new Point(0, 3)),
            new KeyValuePair<string, Point>("double_brl",  new Point(1, 3)),
            new KeyValuePair<string, Point>("mag_curved",  new Point(3, 3)),
            new KeyValuePair<string, Point>("silencer",    new Point(0, 4)),
            new KeyValuePair<string, Point>("noobtube",    new Point(1, 4)),
            new KeyValuePair<string, Point>("drum_mag",    new Point(2, 4)),
            new KeyValuePair<string, Point>("mag_box",     new Point(3, 4)),
            new KeyValuePair<string, Point>("noobgun",     new Point(1, 5)),
            new KeyValuePair<string, Point>("forend",      new Point(2, 5))
        };

        // Exact Nixie digit cells inside font_nixie.512c (scaled proportionally if 256/1024)
        private static readonly KeyValuePair<char, Rectangle>[] sNixieCells512 = {
            new KeyValuePair<char, Rectangle>('0', new Rectangle(12, 388, 42, 56)),
            new KeyValuePair<char, Rectangle>('1', new Rectangle(76, 388, 40, 56)),
            new KeyValuePair<char, Rectangle>('2', new Rectangle(140, 388, 42, 56)),
            new KeyValuePair<char, Rectangle>('3', new Rectangle(204, 388, 42, 56)),
            new KeyValuePair<char, Rectangle>('4', new Rectangle(268, 388, 42, 56)),
            new KeyValuePair<char, Rectangle>('5', new Rectangle(330, 388, 38, 56)),
            new KeyValuePair<char, Rectangle>('6', new Rectangle(392, 388, 42, 56)),
            new KeyValuePair<char, Rectangle>('7', new Rectangle(460, 388, 40, 56)),
            new KeyValuePair<char, Rectangle>('8', new Rectangle(12, 450, 42, 58)),
            new KeyValuePair<char, Rectangle>('9', new Rectangle(72, 450, 42, 58)),
            new KeyValuePair<char, Rectangle>(':', new Rectangle(148, 456, 24, 46))
        };

        public static bool Enabled {
            get { lock (_sync) { return _enabled; } }
            set { lock (_sync) { _enabled = value; } }
        }

        public static bool NixieTelemetryEnabled {
            get { lock (_sync) { return _nixieEnabled; } }
            set { lock (_sync) { _nixieEnabled = value; } }
        }

        public static bool IsLoaded {
            get { lock (_sync) { return _hasAnyIconMask; } }
        }

        public static int LoadedAtlasCount {
            get { lock (_sync) { return _loadedAtlasCount; } }
        }

        public static bool HasNixieDigits {
            get { lock (_sync) { return _enabled && _nixieEnabled && _nixieGlyphs.Count >= 10; } }
        }

        public static bool HasRadioArt {
            get { lock (_sync) { return _enabled && _radioTerminal != null; } }
        }

        public static bool HasLogoM {
            get { lock (_sync) { return _enabled && _logoM != null; } }
        }

        public static Bitmap GetRadioTerminalArt() {
            lock (_sync) { return _enabled ? _radioTerminal : null; }
        }

        public static Bitmap GetLogoM() {
            lock (_sync) { return _enabled ? _logoM : null; }
        }

        /// <summary>
        /// Returns a razor-sharp HighQualityBicubic pre-scaled Metro gold 'M' icon sized to exact toolbar pixels,
        /// avoiding WinForms blurry raw 512x512 ToolStrip downsampling.
        /// </summary>
        public static Bitmap GetLogoM(int size) {
            if (size < 12) size = 12;
            lock (_sync) {
                if (!_enabled || _logoM == null) return null;
                if (_logoMScaled.TryGetValue(size, out Bitmap cached)) {
                    return cached;
                }
                Rectangle vis = MetroIcons.GetVisibleBounds(_logoM);
                if (vis.Width <= 0 || vis.Height <= 0) {
                    vis = new Rectangle(0, 0, _logoM.Width, _logoM.Height);
                }
                int pad = Math.Max(1, size / 14);
                int maxSide = Math.Max(4, size - pad * 2);
                double sc = Math.Min(maxSide / (double)vis.Width, maxSide / (double)vis.Height);
                int dw = Math.Max(1, (int)Math.Round(vis.Width * sc));
                int dh = Math.Max(1, (int)Math.Round(vis.Height * sc));
                int dx = (size - dw) / 2;
                int dy = (size - dh) / 2;

                Bitmap dst = new Bitmap(size, size, PixelFormat.Format32bppArgb);
                using (Graphics g = Graphics.FromImage(dst)) {
                    g.Clear(Color.Transparent);
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    using (var ia = new ImageAttributes()) {
                        ia.SetWrapMode(WrapMode.TileFlipXY);
                        g.DrawImage(_logoM, new Rectangle(dx, dy, dw, dh), vis.X, vis.Y, vis.Width, vis.Height, GraphicsUnit.Pixel, ia);
                    }
                }
                _logoMScaled[size] = dst;
                return dst;
            }
        }

        public static Bitmap GetSteelHeaderTexture() {
            lock (_sync) { return _enabled ? _steelHeader : null; }
        }

        public static bool HasMapWatermark {
            get { lock (_sync) { return _enabled && _mapWatermark != null; } }
        }

        public static Bitmap GetMapWatermarkArt() {
            lock (_sync) { return _enabled ? _mapWatermark : null; }
        }

        public static bool HasSaveIcon {
            get { lock (_sync) { return _enabled && _saveIconSource != null; } }
        }

        /// <summary>
        /// Loads optional Terminal / Export Dialog textures (ui_map watermark and ui_save circular indicator).
        /// Caller retains ownership of input bitmaps.
        /// </summary>
        public static void LoadTerminalArt(Bitmap uiMap, Bitmap uiSave) {
            lock (_sync) {
                RetireBitmap(_mapWatermark);   _mapWatermark = null;
                RetireBitmap(_saveIconSource); _saveIconSource = null;
                foreach (var kv in _renderedSaveIcons) RetireBitmap(kv.Value);
                _renderedSaveIcons.Clear();

                if (uiMap != null && uiMap.Width >= 64 && uiMap.Height >= 64) {
                    // Pre-bake crisp high-res atmospheric Metro map backdrop so painting in DlgExportProgress is instant & clear
                    const int kMaxSide = 768;
                    int dstW = uiMap.Width;
                    int dstH = uiMap.Height;
                    if (dstW > kMaxSide || dstH > kMaxSide) {
                        double sc = (double)kMaxSide / Math.Max(dstW, dstH);
                        dstW = Math.Max(64, (int)Math.Round(dstW * sc));
                        dstH = Math.Max(64, (int)Math.Round(dstH * sc));
                    }
                    Bitmap wm = new Bitmap(dstW, dstH, PixelFormat.Format32bppArgb);
                    using (Graphics g = Graphics.FromImage(wm)) {
                        g.Clear(Color.Transparent);
                        g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                        g.SmoothingMode = SmoothingMode.HighQuality;
                        using (var ia = new ImageAttributes()) {
                            // Warm brightened vintage Metro map tone (~3.2x brighter than legacy 0.12f)
                            var cm = new ColorMatrix {
                                Matrix00 = 1.24f, Matrix11 = 1.12f, Matrix22 = 0.92f, Matrix33 = 0.38f, Matrix44 = 1.0f
                            };
                            ia.SetColorMatrix(cm, ColorMatrixFlag.Default, ColorAdjustType.Bitmap);
                            g.DrawImage(uiMap, new Rectangle(0, 0, dstW, dstH), 0, 0, uiMap.Width, uiMap.Height, GraphicsUnit.Pixel, ia);
                        }
                    }
                    _mapWatermark = wm;
                }

                if (uiSave != null && uiSave.Width >= 16 && uiSave.Height >= 16) {
                    _saveIconSource = new Bitmap(uiSave);
                }
            }
        }

        /// <summary>
        /// Returns a crisp cached ui_save bitmap tinted to the requested state color
        /// (White = Idle/Running, Green = Done, Red = Failed) while preserving its authentic concentric rings.
        /// </summary>
        public static Bitmap GetSaveIcon(int size, Color tint) {
            if (size < 10) size = 10;
            lock (_sync) {
                if (!_enabled || _saveIconSource == null) return null;
                string key = "sv_" + size + "_" + tint.ToArgb();
                if (_renderedSaveIcons.TryGetValue(key, out Bitmap cached)) {
                    return cached;
                }

                Rectangle vis = MetroIcons.GetVisibleBounds(_saveIconSource);
                if (vis.Width <= 0 || vis.Height <= 0) {
                    vis = new Rectangle(0, 0, _saveIconSource.Width, _saveIconSource.Height);
                }
                Bitmap scaled = new Bitmap(size, size, PixelFormat.Format32bppArgb);
                using (Graphics g = Graphics.FromImage(scaled)) {
                    g.Clear(Color.Transparent);
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    using (var ia = new ImageAttributes()) {
                        ia.SetWrapMode(WrapMode.TileFlipXY);
                        var cm = new ColorMatrix {
                            Matrix00 = tint.R / 255.0f,
                            Matrix11 = tint.G / 255.0f,
                            Matrix22 = tint.B / 255.0f,
                            Matrix33 = tint.A / 255.0f,
                            Matrix44 = 1.0f
                        };
                        ia.SetColorMatrix(cm, ColorMatrixFlag.Default, ColorAdjustType.Bitmap);
                        int pad = 1;
                        int side = Math.Max(4, size - pad * 2);
                        g.DrawImage(_saveIconSource, new Rectangle(pad, pad, side, side), vis.X, vis.Y, vis.Width, vis.Height, GraphicsUnit.Pixel, ia);
                    }
                }
                _renderedSaveIcons[key] = scaled;
                return scaled;
            }
        }

        public static void Clear() {
            lock (_sync) {
                ClearLocked();
            }
        }

        /// <summary>
        /// Disposes previously retired bitmaps. Must be called ONLY after UI controls
        /// have rebound their Image properties (e.g. after MainForm.RefreshAppIcons()).
        /// </summary>
        public static void DisposeRetired() {
            List<Bitmap> toDispose;
            lock (_sync) {
                if (_retired.Count == 0) return;
                toDispose = new List<Bitmap>(_retired);
                _retired.Clear();
            }
            for (int i = 0; i < toDispose.Count; ++i) {
                try { toDispose[i]?.Dispose(); } catch { }
            }
        }

        /// <summary>
        /// Releases all active and retired bitmaps during application shutdown.
        /// </summary>
        public static void Shutdown() {
            lock (_sync) {
                ClearLocked();
            }
            DisposeRetired();
        }

        private static void RetireBitmap(Bitmap bmp) {
            if (bmp != null) {
                _retired.Add(bmp);
            }
        }

        private static void ClearLocked() {
            _loadedAtlasCount = 0;
            _hasAnyIconMask = false;
            _wearMask = null;

            RetireBitmap(_steelHeader);   _steelHeader = null;
            RetireBitmap(_radioTerminal); _radioTerminal = null;
            RetireBitmap(_logoM);         _logoM = null;
            RetireBitmap(_mapWatermark);  _mapWatermark = null;
            RetireBitmap(_saveIconSource); _saveIconSource = null;
            foreach (var kv in _logoMScaled) RetireBitmap(kv.Value);
            _logoMScaled.Clear();
            foreach (var kv in _renderedSaveIcons) RetireBitmap(kv.Value);
            _renderedSaveIcons.Clear();

            foreach (var kv in _nixieGlyphs) RetireBitmap(kv.Value);
            _nixieGlyphs.Clear();

            _iconMasks.Clear();
            _weaponMasks.Clear();
            _moduleMasks.Clear();
            _standaloneModuleMasksLoaded = false;

            foreach (var kv in _renderedIcons) RetireBitmap(kv.Value);
            _renderedIcons.Clear();

            foreach (var kv in _renderedNixie) RetireBitmap(kv.Value);
            _renderedNixie.Clear();
            _renderedNixieOrder.Clear();
        }

        /// <summary>
        /// Loads and pre-extracts clean stencil masks, hero art, and Nixie glyphs from the opened Metro archive.
        /// Any atlas parameter may be null (e.g. partial VFX or Metro Exodus); missing slots fall back gracefully.
        /// Caller retains ownership of input bitmaps (or may dispose them immediately after this call returns).
        /// </summary>
        public static void LoadFromAtlases(
            Bitmap uiAttachments,
            Bitmap uiEquipment2,
            Bitmap uiEquipmentNew,
            Bitmap uiFontSymbols,
            Bitmap uiInventory,
            Bitmap uiMultiplayer,
            Bitmap uiMenuElement,
            Bitmap uiLogoM,
            Bitmap fontNixie)
        {
            lock (_sync) {
                ClearLocked();

                // 1. ui_inventory: scratched dark steel header + military stencil wear mask + mouse stencil
                if (uiInventory != null && uiInventory.Width >= 256 && uiInventory.Height >= 256) {
                    _loadedAtlasCount++;
                    Rectangle steelRc = ScaleRect(uiInventory.Width, uiInventory.Height, 1024, 1024, 655, 0, 365, 180);
                    _steelHeader = CropBitmap(uiInventory, steelRc);
                    _wearMask = ExtractWearMask(uiInventory);
                    _iconMasks[MetroIconKind.Mouse] = ExtractChannelMask(
                        uiInventory, ScaleRect(uiInventory.Width, uiInventory.Height, 1024, 1024, 638, 366, 60, 99), 3, false);
                }

                // 2. User-approved Metro stencils (Option 5 Cinema Camera, H1 Human Armor Vest, M1 Mutant Carapace)
                _iconMasks[MetroIconKind.Camera]     = BuildMetroCinemaCameraMask();
                _iconMasks[MetroIconKind.HumanArmor] = BuildHumanArmorMask();
                _iconMasks[MetroIconKind.MutantArmor] = BuildMutantArmorMask();

                // 3. ui_attachments: G-channel right-column Settings gear + 19 halo-free ring-stripped weapon mods
                if (uiAttachments != null && uiAttachments.Width >= 256 && uiAttachments.Height >= 256) {
                    _loadedAtlasCount++;
                    Rectangle gearRc = ScaleRect(uiAttachments.Width, uiAttachments.Height, 1024, 1024, 900, 611, 120, 120);
                    _iconMasks[MetroIconKind.Settings] = ExtractChannelMask(uiAttachments, gearRc, 1, false);

                    for (int i = 0; i < sWeaponGridDefs.Length; ++i) {
                        string id = sWeaponGridDefs[i].Key;
                        Point rc = sWeaponGridDefs[i].Value;
                        GrayMask stripped = ExtractAttachmentGridRingStripped(uiAttachments, rc.X, rc.Y);
                        if (stripped != null) {
                            _weaponMasks[id] = stripped;
                        }
                    }

                    if (_weaponMasks.TryGetValue("collimator", out GrayMask colMask)) {
                        _iconMasks[MetroIconKind.Attach] = colMask;
                    }
                    if (_weaponMasks.TryGetValue("laser", out GrayMask laserMask)) {
                        _iconMasks[MetroIconKind.Alpha] = laserMask;
                    }
                    if (_weaponMasks.TryGetValue("nvg_scope", out GrayMask faceMask)) {
                        _iconMasks[MetroIconKind.FaceTarget] = faceMask;
                    }
                }

                // 4. ui_equipment_2: distressed white HUD stencils (exact verified coordinates!)
                if (uiEquipment2 != null && uiEquipment2.Width >= 256 && uiEquipment2.Height >= 256) {
                    _loadedAtlasCount++;
                    int w = uiEquipment2.Width, h = uiEquipment2.Height;
                    _iconMasks[MetroIconKind.Shading]        = ExtractChannelMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 76, 354, 59, 98), 3, false);
                    _iconMasks[MetroIconKind.Rig]            = ExtractChannelMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 312, 518, 73, 94), 3, false);
                    _iconMasks[MetroIconKind.AutoHud]        = ExtractChannelMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 242, 518, 62, 94), 3, false);
                    _iconMasks[MetroIconKind.HudProps]       = ExtractCleanComponentMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 375, 256, 84, 90), 50);
                    _iconMasks[MetroIconKind.FxFlame]        = ExtractChannelMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 214, 232, 50, 90), 3, false);
                    _iconMasks[MetroIconKind.ExportFiltered] = ExtractChannelMask(uiEquipment2, ScaleRect(w, h, 1024, 1024, 306, 636, 86, 84), 3, false);
                    LoadAtlasModuleMasksLocked(uiEquipment2);
                }

                // 5. ui_font_symbols: converted to unified monochrome Metro stencils with subtle hairline wear
                if (uiFontSymbols != null && uiFontSymbols.Width >= 128 && uiFontSymbols.Height >= 128) {
                    _loadedAtlasCount++;
                    int w = uiFontSymbols.Width, h = uiFontSymbols.Height;
                    _iconMasks[MetroIconKind.FolderOpen] = ExtractLumaCarvedMask(uiFontSymbols, ScaleRect(w, h, 512, 512, 384, 448, 64, 64), 72, true);
                    _iconMasks[MetroIconKind.TextureDb]  = ExtractHollowLoupeMask(uiFontSymbols, ScaleRect(w, h, 512, 512, 256, 128, 64, 64));
                    _iconMasks[MetroIconKind.Tools]      = ExtractLumaCarvedMask(uiFontSymbols, ScaleRect(w, h, 512, 512, 64, 448, 64, 64), 72, true);
                    _iconMasks[MetroIconKind.Console]    = ExtractCarvedNotepadMask(uiFontSymbols, ScaleRect(w, h, 512, 512, 320, 128, 64, 64));
                    _iconMasks[MetroIconKind.Overlays]   = ExtractLumaCarvedMask(uiFontSymbols, ScaleRect(w, h, 512, 512, 128, 384, 64, 64), 72, true);
                    _iconMasks[MetroIconKind.Audio]      = ExtractLumaCarvedMask(uiFontSymbols, ScaleRect(w, h, 512, 512, 384, 320, 64, 64), 60, true);
                    _iconMasks[MetroIconKind.Model3D]    = ExtractChannelMask(uiFontSymbols, ScaleRect(w, h, 512, 512, 256, 320, 64, 64), 3, true);
                }

                // 6. ui_multiplayer: bold crosshair stencil for Focus button
                if (uiMultiplayer != null && uiMultiplayer.Width >= 256 && uiMultiplayer.Height >= 256) {
                    _loadedAtlasCount++;
                    Rectangle cr = ScaleRect(uiMultiplayer.Width, uiMultiplayer.Height, 1024, 1024, 630, 888, 70, 70);
                    _iconMasks[MetroIconKind.Focus] = ExtractChannelMask(uiMultiplayer, cr, 2, false); // BGRA index 2 = Red
                }

                // 7. ui_equipment_new: circular reset arrows (dilated 1px at source so strokes match toolbar weight)
                if (uiEquipmentNew != null && uiEquipmentNew.Width >= 256 && uiEquipmentNew.Height >= 256) {
                    _loadedAtlasCount++;
                    Rectangle rr = ScaleRect(uiEquipmentNew.Width, uiEquipmentNew.Height, 1024, 1024, 90, 600, 108, 100);
                    GrayMask rawRot = ExtractChannelMask(uiEquipmentNew, rr, 3, true);
                    _iconMasks[MetroIconKind.Reset] = DilateMask(rawRot, 1);
                }

                // 8. ui_menu_element: Field Radio Terminal art for Dashboard
                if (uiMenuElement != null && uiMenuElement.Width >= 256 && uiMenuElement.Height >= 256) {
                    _loadedAtlasCount++;
                    Rectangle radioRc = ScaleRect(uiMenuElement.Width, uiMenuElement.Height, 1024, 1024, 412, 526, 608, 494);
                    _radioTerminal = CropBitmap(uiMenuElement, radioRc);
                }

                // 9. ui_m: iconic Metro gold 'M' badge
                if (uiLogoM != null && uiLogoM.Width >= 64 && uiLogoM.Height >= 64) {
                    _loadedAtlasCount++;
                    _logoM = new Bitmap(uiLogoM);
                }

                // 10. font_nixie: glowing amber Nixie digits (0..9 and :)
                if (fontNixie != null && fontNixie.Width >= 256 && fontNixie.Height >= 256) {
                    _loadedAtlasCount++;
                    int w = fontNixie.Width, h = fontNixie.Height;
                    for (int i = 0; i < sNixieCells512.Length; ++i) {
                        char ch = sNixieCells512[i].Key;
                        Rectangle src = sNixieCells512[i].Value;
                        Rectangle scaled = ScaleRect(w, h, 512, 512, src.X, src.Y, src.Width, src.Height);
                        Bitmap glyph = CropAndWarmNixieGlyph(fontNixie, scaled);
                        if (glyph != null) {
                            _nixieGlyphs[ch] = glyph;
                        }
                    }
                }

                EnsureStandaloneModuleMasksLoadedLocked();
                _hasAnyIconMask = (_loadedAtlasCount > 0 && _iconMasks.Count > 1);
            }
        }

        /// <summary>
        /// Attempts to return a cached unified monochrome Metro stencil icon for the requested kind.
        /// Returns null when disabled, archive not loaded, or the specific icon mask was unavailable.
        /// </summary>
        public static Bitmap TryGetIcon(MetroIconKind kind, int size, Color tint, bool shadow = true) {
            if (size < 8) size = 8;
            lock (_sync) {
                if (!_enabled || !_hasAnyIconMask) return null;
                if (!_iconMasks.TryGetValue(kind, out GrayMask mask) || mask == null) return null;

                string key = "ic_" + ((int)kind) + "_" + size + "_" + tint.ToArgb() + "_" + (shadow ? "1" : "0");
                if (_renderedIcons.TryGetValue(key, out Bitmap cached)) {
                    return cached;
                }

                Bitmap bmp = RenderStencilBitmap(mask, size, tint, shadow);
                _renderedIcons[key] = bmp;
                return bmp;
            }
        }

        /// <summary>
        /// Returns a ring-stripped, mathematically centered weapon attachment stencil icon
        /// from ui_attachments.1024c matched by attachment ID / display name.
        /// </summary>
        public static Bitmap GetWeaponAttachmentIcon(string optionId, string displayName, int size, Color tint, bool shadow = true) {
            if (size < 12) size = 12;
            lock (_sync) {
                if (!_enabled || _weaponMasks.Count == 0) return null;
                string slotKey = ResolveWeaponSlotKey(optionId, displayName);
                if (string.IsNullOrEmpty(slotKey) || !_weaponMasks.TryGetValue(slotKey, out GrayMask mask) || mask == null) {
                    return null;
                }

                string key = "wp_" + slotKey + "_" + size + "_" + tint.ToArgb() + "_" + (shadow ? "1" : "0");
                if (_renderedIcons.TryGetValue(key, out Bitmap cached)) {
                    return cached;
                }

                Bitmap bmp = RenderStencilBitmap(mask, size, tint, shadow);
                _renderedIcons[key] = bmp;
                return bmp;
            }
        }

        /// <summary>
        /// Renders a string of digits/colons/spaces using glowing Metro Nixie tube glyphs (font_nixie).
        /// Returns null if Nixie telemetry is disabled or font_nixie was not found in the archive.
        /// </summary>
        public static Bitmap RenderNixieText(string text, int digitHeight) {
            if (string.IsNullOrEmpty(text) || digitHeight < 10) return null;
            lock (_sync) {
                if (!_enabled || !_nixieEnabled || _nixieGlyphs.Count < 10) return null;

                string key = digitHeight + "|" + text;
                if (_renderedNixie.TryGetValue(key, out Bitmap cached)) {
                    return cached;
                }

                int totalW = 4;
                int spaceW = Math.Max(4, (int)Math.Round(digitHeight * 0.28));
                var parts = new List<KeyValuePair<Bitmap, int>>(text.Length);
                for (int i = 0; i < text.Length; ++i) {
                    char ch = text[i];
                    if (ch == ' ') {
                        parts.Add(new KeyValuePair<Bitmap, int>(null, spaceW));
                        totalW += spaceW;
                    } else if (_nixieGlyphs.TryGetValue(ch, out Bitmap glyph) && glyph != null && glyph.Height > 0) {
                        int nw = Math.Max(4, (int)Math.Round(glyph.Width * (digitHeight / (double)glyph.Height)));
                        parts.Add(new KeyValuePair<Bitmap, int>(glyph, nw));
                        totalW += nw + 2;
                    }
                }
                if (parts.Count == 0) return null;

                Bitmap result = new Bitmap(Math.Max(1, totalW), digitHeight, PixelFormat.Format32bppArgb);
                using (Graphics g = Graphics.FromImage(result)) {
                    g.Clear(Color.Transparent);
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    int cx = 2;
                    for (int i = 0; i < parts.Count; ++i) {
                        Bitmap glyph = parts[i].Key;
                        int w = parts[i].Value;
                        if (glyph == null) {
                            cx += w;
                        } else {
                            g.DrawImage(glyph, new Rectangle(cx, 0, w, digitHeight));
                            cx += w + 2;
                        }
                    }
                }

                // Bound cache size so rapidly changing live timecode/FPS never grows unbounded
                while (_renderedNixieOrder.Count >= 128) {
                    string oldest = _renderedNixieOrder.Dequeue();
                    if (_renderedNixie.TryGetValue(oldest, out Bitmap oldBmp)) {
                        _renderedNixie.Remove(oldest);
                        oldBmp?.Dispose();
                    }
                }
                _renderedNixie[key] = result;
                _renderedNixieOrder.Enqueue(key);
                return result;
            }
        }

        /// <summary>
        /// Renders Nixie tube digits re-tinted to a status color (e.g. Green on Done, Red on Error).
        /// Falls back to default warm Nixie amber if tint is Color.Empty.
        /// </summary>
        public static Bitmap RenderNixieTextTinted(string text, int digitHeight, Color tint) {
            if (tint.IsEmpty) return RenderNixieText(text, digitHeight);
            if (string.IsNullOrEmpty(text) || digitHeight < 10) return null;
            lock (_sync) {
                if (!_enabled || !_nixieEnabled || _nixieGlyphs.Count < 10) return null;
                string key = "t_" + digitHeight + "_" + tint.ToArgb() + "|" + text;
                if (_renderedNixie.TryGetValue(key, out Bitmap cached)) {
                    return cached;
                }

                Bitmap baseBmp = RenderNixieText(text, digitHeight);
                if (baseBmp == null) return null;

                int w = baseBmp.Width, h = baseBmp.Height;
                byte[] bgra = ReadBgraRect(baseBmp, new Rectangle(0, 0, w, h));
                Bitmap tinted = new Bitmap(w, h, PixelFormat.Format32bppArgb);
                BitmapData bd = tinted.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
                try {
                    byte[] row = new byte[w * 4];
                    for (int y = 0; y < h; ++y) {
                        int off = y * w * 4;
                        for (int x = 0; x < w; ++x) {
                            int p = off + x * 4;
                            int lum = Math.Max(bgra[p + 2], Math.Max(bgra[p + 1], bgra[p + 0]));
                            int a = bgra[p + 3];
                            int outA = Math.Min(255, (a * lum) / 210);
                            row[x * 4 + 0] = tint.B;
                            row[x * 4 + 1] = tint.G;
                            row[x * 4 + 2] = tint.R;
                            row[x * 4 + 3] = (byte)outA;
                        }
                        Marshal.Copy(row, 0, IntPtr.Add(bd.Scan0, y * bd.Stride), row.Length);
                    }
                } finally {
                    tinted.UnlockBits(bd);
                }

                while (_renderedNixieOrder.Count >= 128) {
                    string oldest = _renderedNixieOrder.Dequeue();
                    if (_renderedNixie.TryGetValue(oldest, out Bitmap oldBmp)) {
                        _renderedNixie.Remove(oldest);
                        oldBmp?.Dispose();
                    }
                }
                _renderedNixie[key] = tinted;
                _renderedNixieOrder.Enqueue(key);
                return tinted;
            }
        }

        /// <summary>
        /// Draws a subtle scratched-steel background over panel headers using ui_inventory steel texture.
        /// Safely paints solid baseColor when no archive art is loaded or disabled.
        /// </summary>
        public static void DrawSteelHeader(Graphics g, Rectangle rect, Color baseColor, float steelOpacity = 0.14f) {
            if (g == null || rect.Width <= 0 || rect.Height <= 0) return;
            using (var br = new SolidBrush(baseColor)) {
                g.FillRectangle(br, rect);
            }
            Bitmap steel = GetSteelHeaderTexture();
            if (steel == null || steelOpacity <= 0.001f) return;

            lock (_sync) {
                if (!_enabled || _steelHeader == null) return;
                using (var ia = new ImageAttributes()) {
                    var cm = new ColorMatrix {
                        Matrix00 = 1f, Matrix11 = 1f, Matrix22 = 1f, Matrix33 = Math.Max(0.02f, Math.Min(0.45f, steelOpacity)), Matrix44 = 1f
                    };
                    ia.SetColorMatrix(cm, ColorMatrixFlag.Default, ColorAdjustType.Bitmap);
                    var prevInterp = g.InterpolationMode;
                    g.InterpolationMode = InterpolationMode.Bilinear;
                    g.DrawImage(_steelHeader, rect, 0, 0, _steelHeader.Width, _steelHeader.Height, GraphicsUnit.Pixel, ia);
                    g.InterpolationMode = prevInterp;
                }
            }
        }

        // ======================================================================
        // Weapon attachment fuzzy mapping (covers Metro 2033 & Last Light Redux)
        // ======================================================================
        private static string ResolveWeaponSlotKey(string optionId, string displayName) {
            string s = ((optionId ?? string.Empty) + " " + (displayName ?? string.Empty)).ToLowerInvariant();
            if (s.Contains("nvg") || s.Contains("envg") || s.Contains("night") || s.Contains("ir_") || s.Contains("пнв") || s.Contains("ночн")) return "nvg_scope";
            if (s.Contains("4x") || s.Contains("x4") || s.Contains("sniper") || s.Contains("снайп")) return "optics_4x";
            if (s.Contains("2x") || s.Contains("x2") || s.Contains("scope") || s.Contains("optic") || s.Contains("optik") || s.Contains("оптик")) return "optics_2x";
            if (s.Contains("collim") || s.Contains("reddot") || s.Contains("reflex") || s.Contains("holo") || s.Contains("коллим")) return "collimator";
            if (s.Contains("laser") || s.Contains("lcu") || s.Contains("лазер") || s.Contains("лцу")) return "laser";
            if (s.Contains("silenc") || s.Contains("suppress") || s.Contains("глушит")) return "silencer";
            if (s.Contains("quad") || s.Contains("4_bar") || s.Contains("4-ств") || s.Contains("четыр")) return "quadbarrel";
            if (s.Contains("double") || s.Contains("duplet") || s.Contains("двуств")) return "double_brl";
            if (s.Contains("noobgun") || s.Contains("shotgun") || s.Contains("дробовик")) return "noobgun";
            if (s.Contains("noobtube") || s.Contains("grenade") || s.Contains("launcher") || s.Contains("гранатом")) return "noobtube";
            if (s.Contains("drum") || s.Contains("барабан")) return "drum_mag";
            if (s.Contains("mag") || s.Contains("clip") || s.Contains("ammo") || s.Contains("магаз") || s.Contains("рож")) {
                if (s.Contains("box") || s.Contains("heavy") || s.Contains("короб")) return "mag_box";
                return "mag_curved";
            }
            if (s.Contains("stock") || s.Contains("butt") || s.Contains("приклад")) return "stock";
            if (s.Contains("forend") || s.Contains("grip") || s.Contains("handguard") || s.Contains("цевь") || s.Contains("рукоят")) return "forend";
            if (s.Contains("vent") || s.Contains("cool") || s.Contains("кожух") || s.Contains("радиатор")) return "barrel_vent";
            if (s.Contains("muzzle") || s.Contains("compens") || s.Contains("brake") || s.Contains("дульн") || s.Contains("компенс")) return "muzzle";
            if (s.Contains("barrel") || s.Contains("long") || s.Contains("ствол")) return "barrel_long";
            if (s.Contains("batt") || s.Contains("accum") || s.Contains("valve") || s.Contains("батар") || s.Contains("баллон")) return "battery_mod";
            return "collimator";
        }

        // ======================================================================
        // Fast LockBits stencil extraction & rendering pipeline
        // ======================================================================
        private static byte[] BuildAlphaGammaLut(double gamma, double gain) {
            byte[] lut = new byte[256];
            for (int i = 0; i < 256; ++i) {
                if (i <= 10) {
                    lut[i] = 0;
                } else {
                    double v = Math.Pow(i / 255.0, gamma) * 255.0 * gain;
                    lut[i] = (byte)(v >= 255.0 ? 255 : (v <= 0.0 ? 0 : (int)v));
                }
            }
            return lut;
        }

        private static Rectangle ScaleRect(int imgW, int imgH, int refW, int refH, int x, int y, int w, int h) {
            double sx = imgW / (double)refW;
            double sy = imgH / (double)refH;
            int rx = Math.Max(0, Math.Min(imgW - 1, (int)Math.Round(x * sx)));
            int ry = Math.Max(0, Math.Min(imgH - 1, (int)Math.Round(y * sy)));
            int rw = Math.Max(1, Math.Min(imgW - rx, (int)Math.Round(w * sx)));
            int rh = Math.Max(1, Math.Min(imgH - ry, (int)Math.Round(h * sy)));
            return new Rectangle(rx, ry, rw, rh);
        }

        private static Bitmap CropBitmap(Bitmap src, Rectangle rc) {
            if (src == null || rc.Width <= 0 || rc.Height <= 0) return null;
            Bitmap dst = new Bitmap(rc.Width, rc.Height, PixelFormat.Format32bppArgb);
            using (Graphics g = Graphics.FromImage(dst)) {
                g.DrawImage(src, new Rectangle(0, 0, rc.Width, rc.Height), rc, GraphicsUnit.Pixel);
            }
            return dst;
        }

        private static byte[] ReadBgraRect(Bitmap bmp, Rectangle rc) {
            int w = rc.Width, h = rc.Height;
            byte[] buf = new byte[w * h * 4];
            BitmapData bd = bmp.LockBits(rc, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            try {
                int rowBytes = w * 4;
                for (int y = 0; y < h; ++y) {
                    IntPtr srcRow = IntPtr.Add(bd.Scan0, y * bd.Stride);
                    Marshal.Copy(srcRow, buf, y * rowBytes, rowBytes);
                }
            } finally {
                bmp.UnlockBits(bd);
            }
            return buf;
        }

        private static GrayMask ExtractChannelMask(Bitmap bmp, Rectangle rc, int bgraChannel, bool applyWear) {
            byte[] bgra = ReadBgraRect(bmp, rc);
            int w = rc.Width, h = rc.Height;
            byte[] data = new byte[w * h];
            for (int i = 0, p = bgraChannel; i < data.Length; ++i, p += 4) {
                data[i] = bgra[p];
            }
            return new GrayMask(w, h, data, applyWear);
        }

        private static GrayMask ExtractLumaCarvedMask(Bitmap bmp, Rectangle rc, int lumaCut, bool applyWear) {
            byte[] bgra = ReadBgraRect(bmp, rc);
            int w = rc.Width, h = rc.Height;
            byte[] data = new byte[w * h];
            for (int i = 0, p = 0; i < data.Length; ++i, p += 4) {
                byte a = bgra[p + 3];
                if (a > 25) {
                    int lum = (bgra[p + 2] * 77 + bgra[p + 1] * 150 + bgra[p] * 29) >> 8;
                    if (lum > lumaCut) {
                        data[i] = a;
                    }
                }
            }
            return new GrayMask(w, h, data, applyWear);
        }

        private static GrayMask ExtractHollowLoupeMask(Bitmap bmp, Rectangle rc) {
            byte[] bgra = ReadBgraRect(bmp, rc);
            int w = rc.Width, h = rc.Height;
            byte[] data = new byte[w * h];
            double cx = w * (21.5 / 64.0);
            double cy = h * (21.5 / 64.0);
            double rMax = Math.Min(w, h) * (13.8 / 64.0);
            double rMax2 = rMax * rMax;
            for (int y = 0; y < h; ++y) {
                int rowOff = y * w;
                double dy = y - cy;
                for (int x = 0; x < w; ++x) {
                    int p = (rowOff + x) * 4;
                    byte a = bgra[p + 3];
                    if (a > 28) {
                        int lum = (bgra[p + 2] * 77 + bgra[p + 1] * 150 + bgra[p] * 29) >> 8;
                        double dx = x - cx;
                        if ((dx * dx + dy * dy) < rMax2 && lum > 152) {
                            data[rowOff + x] = 0;
                        } else {
                            data[rowOff + x] = a;
                        }
                    }
                }
            }
            return new GrayMask(w, h, data, true);
        }

        private static GrayMask ExtractCarvedNotepadMask(Bitmap bmp, Rectangle rc) {
            byte[] bgra = ReadBgraRect(bmp, rc);
            int w = rc.Width, h = rc.Height;
            byte[] data = new byte[w * h];
            for (int i = 0, p = 0; i < data.Length; ++i, p += 4) {
                byte a = bgra[p + 3];
                if (a > 28) {
                    int lum = (bgra[p + 2] * 77 + bgra[p + 1] * 150 + bgra[p] * 29) >> 8;
                    if (lum > 122) {
                        double t = Math.Min(1.0, (lum - 102.0) / 60.0);
                        data[i] = (byte)Math.Min(255, (int)(a * t));
                    }
                }
            }
            return new GrayMask(w, h, data, true);
        }

        /// <summary>
        /// Builds the user-approved Option 5 Metro Cinema Camera stencil mask (128x128),
        /// rendered with the exact same ui_inventory military stencil wear as all archive stencils.
        /// </summary>
        private static GrayMask BuildMetroCinemaCameraMask() {
            const int S = 128;
            using (Bitmap bmp = new Bitmap(S, S, PixelFormat.Format32bppArgb)) {
                using (Graphics g = Graphics.FromImage(bmp)) {
                    g.Clear(Color.Transparent);
                    g.SmoothingMode = SmoothingMode.AntiAlias;
                    using (var white = new SolidBrush(Color.White))
                    using (var cut = new SolidBrush(Color.Black)) {
                        // Rounded camera body
                        using (var path = CreateRoundedRect(new RectangleF(10, 34, 76, 60), 10f)) {
                            g.FillPath(white, path);
                        }
                        // Lens trapezoid
                        g.FillPolygon(white, new[] {
                            new PointF(84, 54), new PointF(118, 36),
                            new PointF(118, 92), new PointF(84, 74)
                        });
                        // Military stencil reel & tally cutouts
                        g.CompositingMode = CompositingMode.SourceCopy;
                        using (var clearBr = new SolidBrush(Color.Transparent)) {
                            g.FillEllipse(clearBr, 24, 48, 30, 30);
                            g.FillRectangle(clearBr, 62, 48, 12, 10);
                        }
                        g.CompositingMode = CompositingMode.SourceOver;
                        g.FillEllipse(white, 32, 56, 14, 14);
                    }
                }
                return ExtractChannelMask(bmp, new Rectangle(0, 0, S, S), 3, true);
            }
        }

        /// <summary>
        /// Builds the user-approved H1 Human Armor stencil mask (128x128 Tactical Plate Carrier Vest)
        /// matching Metro's ui_inventory military stencil wear pipeline.
        /// </summary>
        private static GrayMask BuildHumanArmorMask() {
            const int S = 128;
            using (Bitmap bmp = new Bitmap(S, S, PixelFormat.Format32bppArgb)) {
                using (Graphics g = Graphics.FromImage(bmp)) {
                    g.Clear(Color.Transparent);
                    g.SmoothingMode = SmoothingMode.AntiAlias;
                    using (var white = new SolidBrush(Color.White))
                    using (var clearBr = new SolidBrush(Color.Transparent)) {
                        // Left & right tactical shoulder straps
                        g.FillPolygon(white, new[] {
                            new PointF(34, 12), new PointF(50, 12),
                            new PointF(54, 40), new PointF(30, 40)
                        });
                        g.FillPolygon(white, new[] {
                            new PointF(78, 12), new PointF(94, 12),
                            new PointF(98, 40), new PointF(74, 40)
                        });
                        // Main armored plate carrier torso silhouette
                        g.FillPolygon(white, new[] {
                            new PointF(28, 36), new PointF(46, 36),
                            new PointF(54, 46), new PointF(74, 46),
                            new PointF(82, 36), new PointF(100, 36),
                            new PointF(108, 56), new PointF(112, 108),
                            new PointF(102, 116), new PointF(26, 116),
                            new PointF(16, 108), new PointF(20, 56)
                        });

                        // Crisp stencil cutouts: beveled upper chest seam, 3 MOLLE bars, side buckle notches
                        g.CompositingMode = CompositingMode.SourceCopy;
                        // Upper chest plate cutout frame
                        g.FillPolygon(clearBr, new[] {
                            new PointF(42, 54), new PointF(86, 54),
                            new PointF(92, 62), new PointF(36, 62)
                        });
                        // 3 horizontal MOLLE tactical webbing slots
                        g.FillRectangle(clearBr, 32, 72, 64, 7);
                        g.FillRectangle(clearBr, 32, 86, 64, 7);
                        g.FillRectangle(clearBr, 32, 100, 64, 7);
                        // Subtle vertical pouch dividers on lower MOLLE rows
                        g.CompositingMode = CompositingMode.SourceOver;
                        g.FillRectangle(white, 51, 84, 5, 25);
                        g.FillRectangle(white, 72, 84, 5, 25);
                        // Shoulder strap buckle slots
                        g.CompositingMode = CompositingMode.SourceCopy;
                        g.FillRectangle(clearBr, 37, 22, 10, 5);
                        g.FillRectangle(clearBr, 81, 22, 10, 5);
                    }
                }
                return ExtractChannelMask(bmp, new Rectangle(0, 0, S, S), 3, true);
            }
        }

        /// <summary>
        /// Builds the user-approved M1 Mutant Armor stencil mask (128x128 Segmented Chitin Carapace)
        /// matching Metro's ui_inventory military stencil wear pipeline.
        /// </summary>
        private static GrayMask BuildMutantArmorMask() {
            const int S = 128;
            using (Bitmap bmp = new Bitmap(S, S, PixelFormat.Format32bppArgb)) {
                using (Graphics g = Graphics.FromImage(bmp)) {
                    g.Clear(Color.Transparent);
                    g.SmoothingMode = SmoothingMode.AntiAlias;
                    using (var white = new SolidBrush(Color.White))
                    using (var clearBr = new SolidBrush(Color.Transparent))
                    using (var clearPen = new Pen(Color.Transparent, 7.5f))
                    using (var spinePen = new Pen(Color.Transparent, 4.5f)) {
                        // Outer armored carapace silhouette (pointed beetle/shrimp dorsal shell)
                        using (var shell = new GraphicsPath()) {
                            shell.AddBezier(64, 10, 96, 14, 114, 38, 110, 68);
                            shell.AddBezier(110, 68, 106, 94, 88, 112, 64, 118);
                            shell.AddBezier(64, 118, 40, 112, 22, 94, 18, 68);
                            shell.AddBezier(18, 68, 14, 38, 32, 14, 64, 10);
                            shell.CloseFigure();
                            g.FillPath(white, shell);
                        }

                        // Carve bold curved inter-segment chitin plate seams + central dorsal ridge notch
                        g.CompositingMode = CompositingMode.SourceCopy;
                        clearPen.StartCap = LineCap.Round;
                        clearPen.EndCap = LineCap.Round;
                        // Segment 1 / 2 curved arc (brow crest -> upper back plate)
                        g.DrawArc(clearPen, 12, 34, 104, 42, 200, 140);
                        // Segment 2 / 3 curved arc (mid dorsal plate)
                        g.DrawArc(clearPen, 16, 58, 96, 40, 200, 140);
                        // Segment 3 / 4 curved arc (lower tail plate)
                        g.DrawArc(clearPen, 24, 82, 80, 36, 200, 140);
                        // Subtle serrated side notches at plate overlaps
                        g.FillPolygon(clearBr, new[] { new PointF(14, 46), new PointF(28, 50), new PointF(16, 56) });
                        g.FillPolygon(clearBr, new[] { new PointF(114, 46), new PointF(100, 50), new PointF(112, 56) });
                        g.FillPolygon(clearBr, new[] { new PointF(18, 72), new PointF(32, 74), new PointF(22, 82) });
                        g.FillPolygon(clearBr, new[] { new PointF(110, 72), new PointF(96, 74), new PointF(106, 82) });
                        // Central chitin ridge split line
                        g.DrawLine(spinePen, 64, 24, 64, 108);
                    }
                }
                return ExtractChannelMask(bmp, new Rectangle(0, 0, S, S), 3, true);
            }
        }

        private static GraphicsPath CreateRoundedRect(RectangleF rc, float r) {
            float d = r * 2f;
            var path = new GraphicsPath();
            path.AddArc(rc.X, rc.Y, d, d, 180, 90);
            path.AddArc(rc.Right - d, rc.Y, d, d, 270, 90);
            path.AddArc(rc.Right - d, rc.Bottom - d, d, d, 0, 90);
            path.AddArc(rc.X, rc.Bottom - d, d, d, 90, 90);
            path.CloseFigure();
            return path;
        }

        private static GrayMask ExtractWearMask(Bitmap uiInventory) {
            Rectangle rc = ScaleRect(uiInventory.Width, uiInventory.Height, 1024, 1024, 680, 12, 200, 140);
            byte[] bgra = ReadBgraRect(uiInventory, rc);
            int w = rc.Width, h = rc.Height;
            byte[] lum = new byte[w * h];
            int minL = 255, maxL = 0;
            for (int i = 0, p = 0; i < lum.Length; ++i, p += 4) {
                int v = (bgra[p + 2] * 77 + bgra[p + 1] * 150 + bgra[p] * 29) >> 8;
                lum[i] = (byte)v;
                if (v < minL) minL = v;
                if (v > maxL) maxL = v;
            }
            double span = Math.Max(1.0, maxL - minL);
            byte[] wear = new byte[w * h];
            for (int i = 0; i < lum.Length; ++i) {
                int norm = (int)(((lum[i] - minL) / span) * 255.0);
                // 92% solid 255, hairline bright metal scratches become subtle dark stencil chips (165..225)
                wear[i] = (norm < 175) ? (byte)255 : (byte)Math.Max(165, 255 - (int)((norm - 175) * 1.1));
            }
            return new GrayMask(w, h, wear, false);
        }

        /// <summary>
        /// Halo-free BFS connected-component removal of the 4 broken outer ring arcs in ui_attachments.1024c.
        /// Copies ONLY true inner silhouette components onto a clean zeroed buffer so 0% AA ring halo remains!
        /// </summary>
        private static GrayMask ExtractAttachmentGridRingStripped(Bitmap uiAttachments, int col, int row) {
            Rectangle rc = ScaleRect(uiAttachments.Width, uiAttachments.Height, 1024, 1024, 5 + col * 150, 5 + row * 150, 140, 140);
            byte[] bgra = ReadBgraRect(uiAttachments, rc);
            int w = rc.Width, h = rc.Height;
            byte[] src = new byte[w * h];
            for (int i = 0, p = 1; i < src.Length; ++i, p += 4) {
                src[i] = bgra[p]; // Green channel carries stencil alpha in ui_attachments
            }

            byte[] clean = new byte[w * h];
            bool[] vis = new bool[w * h];
            int[] qx = new int[w * h];
            int[] qy = new int[w * h];
            int[] compIdx = new int[w * h];

            double scale = w / 140.0;
            double cx0 = w * 0.5;
            double cy0 = h * 0.5;
            double r52 = 52.0 * scale;
            double r58 = 58.0 * scale;
            double r47 = 47.0 * scale;
            double r55 = 55.0 * scale;
            double r45 = 45.0 * scale;
            int maxArcPts = (int)Math.Round(1200.0 * scale * scale);
            int maxDustPts = Math.Max(4, (int)Math.Round(25.0 * scale * scale));

            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    int idx0 = y * w + x;
                    if (src[idx0] <= 10 || vis[idx0]) continue;

                    int head = 0, tail = 0, compCount = 0;
                    vis[idx0] = true;
                    qx[tail] = x; qy[tail] = y; tail++;

                    double minR = 1e9;
                    double sumR = 0.0;

                    while (head < tail) {
                        int ux = qx[head], uy = qy[head];
                        head++;
                        int ui = uy * w + ux;
                        compIdx[compCount++] = ui;

                        double dx = ux - cx0, dy = uy - cy0;
                        double r = Math.Sqrt(dx * dx + dy * dy);
                        if (r < minR) minR = r;
                        sumR += r;

                        if (ux + 1 < w) { int ni = ui + 1; if (!vis[ni] && src[ni] > 10) { vis[ni] = true; qx[tail] = ux + 1; qy[tail] = uy; tail++; } }
                        if (ux - 1 >= 0) { int ni = ui - 1; if (!vis[ni] && src[ni] > 10) { vis[ni] = true; qx[tail] = ux - 1; qy[tail] = uy; tail++; } }
                        if (uy + 1 < h) { int ni = ui + w; if (!vis[ni] && src[ni] > 10) { vis[ni] = true; qx[tail] = ux; qy[tail] = uy + 1; tail++; } }
                        if (uy - 1 >= 0) { int ni = ui - w; if (!vis[ni] && src[ni] > 10) { vis[ni] = true; qx[tail] = ux; qy[tail] = uy - 1; tail++; } }
                    }

                    double avgR = sumR / Math.Max(1, compCount);
                    bool isOuterArc =
                        (minR > r52 && avgR > r58) ||
                        (compCount < maxArcPts && minR > r47 && avgR > r55) ||
                        (compCount < maxDustPts && minR > r45);

                    if (!isOuterArc) {
                        for (int k = 0; k < compCount; ++k) {
                            int pi = compIdx[k];
                            clean[pi] = src[pi];
                        }
                    }
                }
            }

            return new GrayMask(w, h, clean, false);
        }

        private static GrayMask DilateMask(GrayMask src, int radius) {
            if (src == null || radius <= 0) return src;
            int pw = src.Width + radius * 2;
            int ph = src.Height + radius * 2;
            byte[] dst = new byte[pw * ph];
            for (int y = 0; y < ph; ++y) {
                for (int x = 0; x < pw; ++x) {
                    byte maxV = 0;
                    for (int dy = -radius; dy <= radius; ++dy) {
                        int sy = y - radius + dy;
                        if (sy < 0 || sy >= src.Height) continue;
                        int sRow = sy * src.Width;
                        for (int dx = -radius; dx <= radius; ++dx) {
                            int sx = x - radius + dx;
                            if (sx < 0 || sx >= src.Width) continue;
                            byte v = src.Data[sRow + sx];
                            if (v > maxV) maxV = v;
                        }
                    }
                    dst[y * pw + x] = maxV;
                }
            }
            return new GrayMask(pw, ph, dst, src.ApplyWear);
        }

        private static Bitmap CropAndWarmNixieGlyph(Bitmap src, Rectangle rc) {
            byte[] bgra = ReadBgraRect(src, rc);
            int w = rc.Width, h = rc.Height;
            Bitmap dst = new Bitmap(w, h, PixelFormat.Format32bppArgb);
            BitmapData bd = dst.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            try {
                byte[] outRow = new byte[w * 4];
                for (int y = 0; y < h; ++y) {
                    int rowOff = y * w * 4;
                    for (int x = 0; x < w; ++x) {
                        int p = rowOff + x * 4;
                        int b = (int)(bgra[p + 0] * 0.35);
                        int g = (int)(bgra[p + 1] * 0.78);
                        int r = (int)(bgra[p + 2] * 1.15);
                        outRow[x * 4 + 0] = (byte)(b > 255 ? 255 : b);
                        outRow[x * 4 + 1] = (byte)(g > 255 ? 255 : g);
                        outRow[x * 4 + 2] = (byte)(r > 255 ? 255 : r);
                        outRow[x * 4 + 3] = bgra[p + 3];
                    }
                    Marshal.Copy(outRow, 0, IntPtr.Add(bd.Scan0, y * bd.Stride), outRow.Length);
                }
            } finally {
                dst.UnlockBits(bd);
            }
            return dst;
        }

        /// <summary>
        /// Renders a GrayMask into a crisp, mathematically centered, luminance-normalized Metro monochrome stencil Bitmap.
        /// </summary>
        private static Bitmap RenderStencilBitmap(GrayMask mask, int size, Color tint, bool shadow) {
            // 1. Tight bbox at threshold > 28 (zero halo drift!)
            int x0 = mask.Width, y0 = mask.Height, x1 = -1, y1 = -1;
            for (int y = 0; y < mask.Height; ++y) {
                int row = y * mask.Width;
                for (int x = 0; x < mask.Width; ++x) {
                    if (mask.Data[row + x] > 28) {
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
            int side = Math.Max(bw, bh);
            int ox = (side - bw) / 2;
            int oy = (side - bh) / 2;

            // 2. Build centered square ARGB source mask for HighQualityBicubic downscaling
            byte[] scaledAlpha = new byte[size * size];
            using (Bitmap sqBmp = new Bitmap(side, side, PixelFormat.Format32bppArgb))
            using (Bitmap resBmp = new Bitmap(size, size, PixelFormat.Format32bppArgb)) {
                BitmapData sbd = sqBmp.LockBits(new Rectangle(0, 0, side, side), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
                try {
                    byte[] rowBuf = new byte[side * 4];
                    for (int y = 0; y < side; ++y) {
                        Array.Clear(rowBuf, 0, rowBuf.Length);
                        int sy = y - oy;
                        if (sy >= 0 && sy < bh) {
                            int mRow = (y0 + sy) * mask.Width + x0;
                            for (int x = 0; x < bw; ++x) {
                                byte v = mask.Data[mRow + x];
                                int dp = (ox + x) * 4;
                                rowBuf[dp + 0] = v;
                                rowBuf[dp + 1] = v;
                                rowBuf[dp + 2] = v;
                                rowBuf[dp + 3] = v;
                            }
                        }
                        Marshal.Copy(rowBuf, 0, IntPtr.Add(sbd.Scan0, y * sbd.Stride), rowBuf.Length);
                    }
                } finally {
                    sqBmp.UnlockBits(sbd);
                }

                using (Graphics g = Graphics.FromImage(resBmp)) {
                    g.Clear(Color.Transparent);
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    // Safety inner padding so stencil edges and optional 1px drop shadow never touch bitmap bounds
                    int innerPad = (size >= 24) ? 2 : 1;
                    int shadowRoom = shadow ? 1 : 0;
                    int targetSide = Math.Max(4, size - innerPad * 2 - shadowRoom);
                    int dstX = (size - targetSide) / 2;
                    int dstY = (size - targetSide - shadowRoom) / 2;
                    using (var ia = new ImageAttributes()) {
                        ia.SetWrapMode(WrapMode.TileFlipXY);
                        g.DrawImage(sqBmp, new Rectangle(dstX, dstY, targetSide, targetSide), 0, 0, side, side, GraphicsUnit.Pixel, ia);
                    }
                }

                byte[] resBgra = ReadBgraRect(resBmp, new Rectangle(0, 0, size, size));
                for (int i = 0, p = 3; i < scaledAlpha.Length; ++i, p += 4) {
                    scaledAlpha[i] = resBgra[p];
                }
            }

            // 3. Mild 3x3 unsharp mask on alpha channel for razor-sharp edges at 20-36px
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
                    int v = c + ((c - blur) * 9) / 10;
                    sharp[yCurr + x] = (byte)(v < 0 ? 0 : (v > 255 ? 255 : v));
                }
            }

            // 4. Normalize peak alpha to 255 & apply gamma boost so ALL icons share identical brightness!
            int hi = 0;
            for (int i = 0; i < sharp.Length; ++i) {
                if (sharp[i] > hi) hi = sharp[i];
            }
            if (hi > 16 && hi < 250) {
                double sc = 255.0 / hi;
                for (int i = 0; i < sharp.Length; ++i) {
                    int v = (int)(sharp[i] * sc);
                    sharp[i] = (byte)(v > 255 ? 255 : v);
                }
            }
            for (int i = 0; i < sharp.Length; ++i) {
                sharp[i] = _alphaGammaLut[sharp[i]];
            }

            // 5. Optional subtle military stencil hairline wear (sampled from ui_inventory steel scratches)
            if (mask.ApplyWear && _wearMask != null && _wearMask.Width > 0 && _wearMask.Height > 0) {
                int ww = _wearMask.Width, wh = _wearMask.Height;
                for (int y = 0; y < size; ++y) {
                    int wy = (y * wh) / size;
                    int wRow = wy * ww;
                    int sRow = y * size;
                    for (int x = 0; x < size; ++x) {
                        int wx = (x * ww) / size;
                        sharp[sRow + x] = (byte)((sharp[sRow + x] * _wearMask.Data[wRow + wx]) / 255);
                    }
                }
            }

            // 6. Composite tinted foreground over optional 1px vertical dark micro-shadow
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
                        int sa = (shadow && prevRow >= 0) ? (sharp[prevRow + x] * 48) / 100 : 0;
                        int dp = x * 4;
                        if (fa == 0 && sa == 0) {
                            row[dp] = 0; row[dp + 1] = 0; row[dp + 2] = 0; row[dp + 3] = 0;
                        } else if (sa == 0) {
                            row[dp] = tb; row[dp + 1] = tg; row[dp + 2] = tr; row[dp + 3] = (byte)fa;
                        } else {
                            // Standard Porter-Duff SourceOver: tinted fg over black shadow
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
    }
}
