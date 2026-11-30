using System.Collections.Generic;

namespace MetroEXMcp {
    public static class McpToolCatalog {
        private static Dictionary<string, object> Prop(string type, string desc) {
            return new Dictionary<string, object> {
                ["type"] = type,
                ["description"] = desc
            };
        }

        private static Dictionary<string, object> Tool(
            string name,
            string description,
            Dictionary<string, object> properties = null,
            string[] required = null) {
            var schema = new Dictionary<string, object> {
                ["type"] = "object",
                ["properties"] = properties ?? new Dictionary<string, object>()
            };
            if (required != null && required.Length > 0) {
                schema["required"] = required;
            }
            return new Dictionary<string, object> {
                ["name"] = name,
                ["description"] = description,
                ["inputSchema"] = schema
            };
        }

        public static List<Dictionary<string, object>> GetTools() {
            return new List<Dictionary<string, object>> {
                Tool("app_get_state",
                    "Returns current MetroEX application state (mode, loaded game/VFX, active panel, selected file, DX11 status, performance metrics, settings)."),

                Tool("app_get_logs",
                    "Queries the in-memory structured TelemetryLog ring buffer (Info/Warning/Error/MCP entries).",
                    new Dictionary<string, object> {
                        ["since_id"] = Prop("integer", "Return only entries with id > since_id."),
                        ["min_level"] = Prop("integer", "Minimum log level: 0=Info, 1=Warning, 2=Error."),
                        ["limit"] = Prop("integer", "Maximum number of entries to return (default 100)."),
                        ["contains"] = Prop("string", "Optional case-insensitive substring filter."),
                        ["category"] = Prop("string", "Optional category filter (e.g. core, mcp, ui).")
                    }),

                Tool("app_get_ui_tree",
                    "GUI mode only: dumps the live WinForms control tree (name, type, bounds, visible, enabled, text) for UI layout diagnostics.",
                    new Dictionary<string, object> {
                        ["max_depth"] = Prop("integer", "Maximum recursion depth (default 8).")
                    }),

                Tool("app_capture_screenshot",
                    "GUI mode only: captures a PNG screenshot of MainForm (with DX11 viewport AND live open dropdowns/context menus/owned dialogs composited), an active child dialog, live screen capture, DX11 viewport alone, or 2D ImagePanel.",
                    new Dictionary<string, object> {
                        ["target"] = Prop("string", "Capture target: 'window' (default, composites DX11 + live popups/dialogs), 'dialog', 'screen_window', 'viewport', or 'image_panel'."),
                        ["save_path"] = Prop("string", "Optional file path to save the PNG on disk."),
                        ["include_base64"] = Prop("boolean", "Include PNG as MCP image content (default true).")
                    }),

                Tool("ui_interact",
                    "GUI mode only: drives real WinForms UI controls, live dropdown menus, context menus, TreeView expand/collapse, search filter typing, and live dialogs so UI states and popups can be tested & visually captured without bypassing the UI.",
                    new Dictionary<string, object> {
                        ["action"] = Prop("string", "Action to perform: 'click' | 'type_filter' | 'filter_motions' | 'select_motion' | 'tree_collapse' | 'tree_expand' | 'open_dropdown' | 'close_popups' | 'open_dialog' | 'close_dialog'."),
                        ["target"] = Prop("string", "Control/ToolStripItem/TreeNode/Dialog name (e.g. 'btnExplorerCollapseAll', 'btnExplorerDeep', 'btnClearFilter', 'toolBtnFileOpen', 'toolStripSplitButton1', 'ctxMenuExportTexture', 'ctxMenuExportFolder', 'lstLods', 'settings', 'model_info', 'about', or a TreeNode name/path)."),
                        ["value"] = Prop("string", "Optional text value (used by 'type_filter' or optional extra target node for context menu).")
                    },
                    new[] { "action" }),

                Tool("vfs_open_game_folder",
                    "Opens a Metro game directory (loads content.vfx, optional patches, and databases).",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Absolute path to the Metro game folder.")
                    },
                    new[] { "path" }),

                Tool("vfs_open_vfx",
                    "Opens a single .vfx archive file and loads associated databases.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Absolute path to the .vfx file.")
                    },
                    new[] { "path" }),

                Tool("vfs_get_summary",
                    "Returns summary metadata for the loaded VFS, game version, file/folder counts, and loaded databases."),

                Tool("vfs_list_dir",
                    "Lists direct children (folders and files) of a VFS directory path.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "VFS folder path (empty for root)."),
                        ["offset"] = Prop("integer", "Pagination offset (default 0)."),
                        ["limit"] = Prop("integer", "Max items to return (default 200).")
                    }),

                Tool("vfs_search_files",
                    "Searches files across the loaded VFS by substring and/or file extension.",
                    new Dictionary<string, object> {
                        ["query"] = Prop("string", "Case-insensitive substring to match against full VFS path."),
                        ["extension"] = Prop("string", "Optional file suffix filter, e.g. '.model', '.512c', '.vba', '.lng'."),
                        ["limit"] = Prop("integer", "Max results (default 100).")
                    }),

                Tool("vfs_select_file",
                    "GUI mode only: selects a file in the explorer tree and loads it into the active viewer (Texture/Model/Sound/Localization).",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Full VFS path to select, e.g. content\\meshes\\...\\.model")
                    },
                    new[] { "path" }),

                Tool("inspect_model",
                    "Deep binary & structural inspection of a .model asset (or the currently displayed model): raw subchunks, header version, meshes, materials, LODs, skeleton bones, and motions list.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Optional VFS path to a .model file. If omitted, inspects the currently loaded GUI model.")
                    }),

                Tool("inspect_motion_curves",
                    "Deep diagnostic inspection of a model's motion animation curves (Redux/Exodus header, flags, affected bones, keyframes, NaN/quaternion/scale anomaly check).",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Optional VFS path to the .model file (if omitted, uses currently loaded GUI model)."),
                        ["motion_index"] = Prop("integer", "Zero-based index of the motion to inspect (optional if motion_name is specified)."),
                        ["motion_name"] = Prop("string", "Optional motion name (case-insensitive exact or substring match) alternative to motion_index."),
                        ["bone_filter"] = Prop("string", "Optional case-insensitive bone name filter."),
                        ["max_samples"] = Prop("integer", "Max sample points per curve to include (default 6).")
                    }),

                Tool("compare_motion_seam",
                    "Compares boundary poses between two animations on a model (default: motion_a end frame vs motion_b start frame) to verify transition continuity (30->30, 30->120, 120->30). Reports exact max position/rotation mismatch, top affected bones, and automatic Original VFX vs Local Patch Overlay comparison + per-clip boundary drift.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Optional VFS path to the .model file (if omitted in GUI mode, uses currently loaded model)."),
                        ["motion_a"] = Prop("string", "First animation name (or numeric index), e.g. outgoing clip."),
                        ["motion_a_index"] = Prop("integer", "Optional zero-based index for motion_a."),
                        ["sample_a"] = Prop("string", "Evaluation point on motion_a: 'end' (default, exact curveMaxTime), 'start' (0.0), or numeric seconds."),
                        ["motion_b"] = Prop("string", "Second animation name (or numeric index), e.g. incoming clip."),
                        ["motion_b_index"] = Prop("integer", "Optional zero-based index for motion_b."),
                        ["sample_b"] = Prop("string", "Evaluation point on motion_b: 'start' (default, 0.0), 'end', or numeric seconds."),
                        ["partition_mode"] = Prop("string", "Partition mode: 'auto' (default), 'raw', 'delta_face', or partition name/index."),
                        ["eval_driven_bones"] = Prop("boolean", "Evaluate procedural driven_bones (default true)."),
                        ["compare_original_vs_patched"] = Prop("boolean", "Also evaluate both clips from original unpatched VFX to report seam delta and per-clip boundary drift (default true)."),
                        ["top_bones"] = Prop("integer", "Number of top-mismatched bones to include (default 10).")
                    }),

                Tool("analyze_animation",
                    "Deterministic forensic analysis of a single model animation via MetroPoseEvaluator: per-bone velocities, bind deltas, segment stretch, curve metadata, deterministic anomaly classification, and optional BlackBox per-frame JSONL streaming.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Optional VFS path to the .model file (if omitted in GUI mode, uses currently loaded model)."),
                        ["motion_index"] = Prop("integer", "Zero-based index of the motion to analyze (optional if motion_name is specified)."),
                        ["motion_name"] = Prop("string", "Optional motion name (case-insensitive exact or substring match) alternative to motion_index."),
                        ["partition_mode"] = Prop("string", "Partition mode: 'auto' (default), 'raw', 'delta_face', or explicit skeleton partition name/index."),
                        ["eval_driven_bones"] = Prop("boolean", "Evaluate procedural driven_bones twist rules (default true)."),
                        ["lock_root"] = Prop("boolean", "Lock root bone translation+tilt during analysis (default false)."),
                        ["root_motion_mode"] = Prop("string", "Root motion mode: 'raw' (default), 'lock_full' (lock pos + strip pitch/roll tilt), 'lock_pos' (legacy pos-only lock), or 'xform' (apply 4A XForm world root motion)."),
                        ["apply_xform"] = Prop("boolean", "Shortcut to apply 4A XForm root-motion curve during analysis."),
                        ["sample_fps"] = Prop("number", "Sampling rate in frames per second (default 30)."),
                        ["bone_filter"] = Prop("string", "Optional case-insensitive bone name or index filter for per-bone stats output."),
                        ["include_frames"] = Prop("boolean", "Include per-frame root/max-step summary array in JSON response (default false)."),
                        ["jsonl_out_path"] = Prop("string", "Optional disk path to stream per-frame BlackBox JSONL telemetry."),
                        ["root_teleport_m"] = Prop("number", "Root bone single-step teleport threshold in meters (default 0.18)."),
                        ["bone_teleport_m"] = Prop("number", "Non-root bone single-step teleport threshold in meters (default 0.25)."),
                        ["face_offset_warn_mm"] = Prop("number", "Mean facial bone bind-delta warning threshold in millimeters (default 5.0)."),
                        ["stretch_ratio_warn"] = Prop("number", "Bone segment length deviation warning ratio (default 0.25)."),
                        ["root_accel_info_mps2"] = Prop("number", "INFO-level root linear acceleration spike threshold in m/s^2 (default 8.0).")
                    }),

                Tool("audit_model_animations",
                    "High-speed memory-safe deterministic batch audit across all animations of a model (stack-local motion loading, aggregated anomaly counts, top-K flagged clips, optional JSONL stream).",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Optional VFS path to the .model file (if omitted in GUI mode, uses currently loaded model)."),
                        ["partition_mode"] = Prop("string", "Partition mode: 'auto' (default), 'raw', 'delta_face', or explicit skeleton partition name/index."),
                        ["eval_driven_bones"] = Prop("boolean", "Include procedural driven_bones option flag (default true)."),
                        ["motion_filter"] = Prop("string", "Optional case-insensitive substring filter on motion name or path."),
                        ["offset"] = Prop("integer", "Pagination offset into filtered motions (default 0)."),
                        ["limit"] = Prop("integer", "Maximum number of motions to audit (0 = all, default 0)."),
                        ["only_anomalies"] = Prop("boolean", "Only include motions with CRITICAL/WARN anomalies in top results and JSONL (default false)."),
                        ["top_k"] = Prop("integer", "Maximum number of top anomalous motions to return (default 25, 0 = all)."),
                        ["jsonl_out_path"] = Prop("string", "Optional disk path to stream one summary JSONL line per audited motion."),
                        ["sample_fps"] = Prop("number", "Sampling rate in frames per second (default 30)."),
                        ["root_teleport_m"] = Prop("number", "Root bone single-step teleport threshold in meters (default 0.18)."),
                        ["bone_teleport_m"] = Prop("number", "Non-root bone single-step teleport threshold in meters (default 0.25)."),
                        ["face_offset_warn_mm"] = Prop("number", "Mean facial bone bind-delta warning threshold in millimeters (default 5.0)."),
                        ["stretch_ratio_warn"] = Prop("number", "Bone segment length deviation warning ratio (default 0.25).")
                    }),

                Tool("inspect_bone_metrics",
                    "Inspects per-bone transforms, bind deltas, linear/angular velocities, partition weights, procedural/FaceFX flags, and curve metadata from the live GUI RenderPanel pose or headless evaluation.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Optional VFS path to the .model file (if omitted in GUI mode, inspects the live RenderPanel pose)."),
                        ["motion_index"] = Prop("integer", "Optional zero-based motion index for headless pose evaluation (-1 for bind pose)."),
                        ["motion_name"] = Prop("string", "Optional motion name alternative to motion_index."),
                        ["time_sec"] = Prop("number", "Evaluation timestamp in seconds for headless evaluation (default 0.0)."),
                        ["bone_filter"] = Prop("string", "Optional case-insensitive substring filter on bone name (or exact bone index)."),
                        ["section_filter"] = Prop("string", "Visible bone section filter: 'all', 'none', or comma-separated 'root,spine,head,face,l_arm,r_arm,legs,gear,loc_aux'."),
                        ["partition_mode"] = Prop("string", "Partition mode for headless evaluation: 'auto' (default), 'raw', 'delta_face', or partition name/index."),
                        ["eval_driven_bones"] = Prop("boolean", "Evaluate procedural driven_bones in headless mode (default true)."),
                        ["root_motion_mode"] = Prop("string", "Root motion mode for headless evaluation: 'raw', 'lock_full', 'lock_pos', or 'xform'.")
                    }),

                Tool("inspect_facefx",
                    "Inspects a FaceFX (.facefx_ingame) actor by direct VFS path or auto-discovered from a model's skeleton: actor metadata, available languages, FxMasterBoneList skeleton mapping, and filtered FxAnim entries.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "Optional VFS path to a .model (auto-discovers skeleton's FaceFX actor) or direct .facefx_ingame file. If omitted in GUI mode, uses currently loaded model."),
                        ["lang"] = Prop("string", "Optional preferred FaceFX language code (e.g. 'us', 'ru', 'en', 'de')."),
                        ["anim_filter"] = Prop("string", "Optional case-insensitive substring filter on FaceFX group or animation name."),
                        ["limit"] = Prop("integer", "Maximum number of FaceFX animations to return (default 100, 0 = all).")
                    }),

                Tool("inspect_texture",
                    "Inspects a Metro texture file (.dds, .512, .1024, .2048, .512c, .1024c, .2048c): PixelFormat, dimensions, mips, cubemap, crunch flag, and TexturesDatabase surface set.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "VFS path to the texture file.")
                    },
                    new[] { "path" }),

                Tool("inspect_config_bin",
                    "Lists or filters chunks inside the loaded content\\config.bin database.",
                    new Dictionary<string, object> {
                        ["filter"] = Prop("string", "Optional case-insensitive substring filter on config name."),
                        ["offset"] = Prop("integer", "Pagination offset (default 0)."),
                        ["limit"] = Prop("integer", "Max entries to return (default 100).")
                    }),

                Tool("inspect_localization",
                    "Inspects key-value string entries inside a .lng localization file.",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "VFS path to the .lng file."),
                        ["filter"] = Prop("string", "Optional filter on key or value."),
                        ["offset"] = Prop("integer", "Pagination offset (default 0)."),
                        ["limit"] = Prop("integer", "Max entries to return (default 100).")
                    },
                    new[] { "path" }),

                Tool("inspect_sound",
                    "Inspects a .vba sound file (OGG raw size, decoded PCM/WAV channels, sample rate, duration).",
                    new Dictionary<string, object> {
                        ["path"] = Prop("string", "VFS path to the .vba sound file.")
                    },
                    new[] { "path" }),

                Tool("viewer_set_options",
                    "GUI mode only: controls the 3D/2D viewer options (wireframe, collision, grid, bones, projection, bone names/sections/selection/focus, partition mode, driven bones, FaceFX playback, inspector tab, alpha, LOD, motion selection, play/stop, animation timestamp, camera presets/orbit/pan/fly).",
                    new Dictionary<string, object> {
                        ["wireframe"] = Prop("boolean", "Toggle 3D wireframe mode."),
                        ["collision"] = Prop("boolean", "Toggle 3D collision mesh visibility."),
                        ["grid"] = Prop("boolean", "Toggle 3D floor grid and RGB coordinate axes."),
                        ["bones"] = Prop("boolean", "Toggle 3D X-Ray skeleton bones overlay."),
                        ["projection"] = Prop("string", "3D camera projection mode: 'perspective' or 'ortho' (or 'orthographic')."),
                        ["bone_names"] = Prop("boolean", "Toggle 3D screen-space bone name labels overlay."),
                        ["bone_sections"] = Prop("string", "Visible bone sections filter: 'all', 'none', or comma-separated 'root,spine,head,face,l_arm,r_arm,legs,gear,loc_aux'."),
                        ["selected_bone"] = Prop("string", "Select a skeleton bone by name or numeric index (empty or '-1' to clear)."),
                        ["focus_bone"] = Prop("string", "Focus and frame the 3D camera onto a skeleton bone by name or numeric index."),
                        ["partition_mode"] = Prop("string", "Animation partition/retarget mode: 'auto', 'raw', 'delta_face', or explicit skeleton partition name/index."),
                        ["eval_driven_bones"] = Prop("boolean", "Enable or disable procedural driven_bones twist evaluation."),
                        ["face_base_mode"] = Prop("string", "Base Face Pose layer mode from Chunk 34 motion_substs: 'auto' (default, applies model's face_idle_<character> on head partition) or 'off' (raw bind pose)."),
                        ["apply_motion_subst"] = Prop("boolean", "Auto-apply Chunk 34 motion substitutions on selection (e.g. face_idle_0 -> face_idle_khan, default true)."),
                        ["face_delta"] = Prop("boolean", "Enable additive skeleton face_idle_delta micro-expression & blink overlay on top of Base Face Pose."),
                        ["face_delta_time"] = Prop("number", "Set exact timestamp in seconds for the additive face_idle_delta layer."),
                        ["motion_category"] = Prop("string", "Filter Motions list by category: 'all', 'recommended', 'face_model', 'face_delta', 'face_other', or 'body'."),
                        ["motion_generation"] = Prop("string", "Filter Motions list by generation: 'all', 'native_120fps', 'legacy_30fps', or 'patched'."),
                        ["use_patched_motions"] = Prop("boolean", "Live A/B toggle for local legacy motion patch overlay (patches\\m33_legacy_motions\\). Reloads active motion preserving playhead without resetting camera."),
                        ["facefx_actor"] = Prop("string", "Load FaceFX actor by language code (e.g. 'us', 'ru') or direct VFS path to .facefx_ingame (empty to clear)."),
                        ["facefx_anim"] = Prop("string", "Select FaceFX animation by name, 'group\\anim', or numeric index."),
                        ["facefx_play"] = Prop("boolean", "Start or stop FaceFX animation playback."),
                        ["facefx_time"] = Prop("number", "Seek FaceFX animation playhead to exact time in seconds."),
                        ["facefx_weight"] = Prop("number", "Set FaceFX facial blend weight (0.0 to 1.0)."),
                        ["inspector_tab"] = Prop("string", "Switch right-hand Model Inspector tab: 'motions', 'bones', 'facefx', 'attachments' ('mods'), or 'textures'."),
                        ["ui_language"] = Prop("string", "Switch live UI language: 'en' (English) or 'ru' (Russian)."),
                        ["lock_root"] = Prop("boolean", "Lock root bone (pos + pitch/roll tilt stabilization) during animation playback."),
                        ["root_motion_mode"] = Prop("string", "Root motion mode: 'raw' (default), 'lock_full' (lock pos + strip tilt wobble), 'lock_pos' (legacy pos-only lock), or 'xform' (apply 4A XForm world travel curve)."),
                        ["apply_xform"] = Prop("boolean", "Shortcut to enable or disable 4A XForm world root-motion curve playback."),
                        ["shading_mode"] = Prop("integer", "3D shading mode: 0=PBR+Bump, 1=Unlit Albedo, 2=Normals, 3=Matcap Clay, 4=UV Checker."),
                        ["anim_speed"] = Prop("number", "Animation playback speed multiplier (0.25 to 2.0)."),
                        ["step_frame"] = Prop("integer", "Step animation by delta frames (e.g. +1 or -1)."),
                        ["attach_model_path"] = Prop("string", "VFS path of a secondary .model to attach to the current model (e.g. HUD weapon, upgrade attachment, or NPC gear)."),
                        ["attach_bone"] = Prop("integer", "Legacy target bone index for attached model (-1 for root origin / co-animated HUD sync)."),
                        ["attach_target"] = Prop("string", "Rich attachment target: 'root' (co-animated HUD sync), 'bone:<name|idx>', 'locator:<name|idx>' (e.g. 'locator:loc_glushak'), or 'aux:<name|idx>'."),
                        ["sync_attached_anim"] = Prop("boolean", "Synchronize the attached model's matching animation clip and playhead with the primary model (default true)."),
                        ["auto_attach_hud"] = Prop("boolean", "Auto-attach matching HUD weapon to HUD hands (and HUD hands to HUD weapon) when selecting an animation (default true, persisted in Settings)."),
                        ["enable_hud_props"] = Prop("boolean", "Auto-show interactive HUD props (worn gasmask, lighter+flame, NVG, wristwatch, grenade, knife) on matching HUD hands animations (default true)."),
                        ["auto_attach_mags"] = Prop("boolean", "Auto-attach animation-matched HUD weapon attachments & magazines (forend/stock/barrel/optics/grenade/shotgun/quad/mag; default true)."),
                        ["auto_attach_mods"] = Prop("boolean", "Alias for auto_attach_mags: enable or disable automatic weapon attachment selection per animation."),
                        ["hide_reload_chamber"] = Prop("boolean", "Simulate empty target chamber/barrel during reload animations on Shambler, Bigun, Duplet, and Revolver (default true)."),
                        ["weapon_attachment_id"] = Prop("string", "Toggle an individual weapon attachment option ID (e.g. 'forend', 'stock_big', 'barrel_long', 'silencer', 'laser', 'scope', 'collimator', 'envg', 'noobtube', 'noobgun', 'quadbarrel', 'mag_big')."),
                        ["weapon_attachment_enabled"] = Prop("boolean", "Target ON/OFF state for weapon_attachment_id (default true)."),
                        ["reset_weapon_attachments"] = Prop("boolean", "Reset current weapon attachments to auto-recommended loadout for active animation."),
                        ["clear_weapon_attachments"] = Prop("boolean", "Remove all currently attached modular weapon sub-attachments."),
                        ["hud_delta_auto_base"] = Prop("boolean", "Auto-layer matching weapon idle pose under additive HUD delta animations (flags & 0x40 like attack/tamerlan/delta; default true)."),
                        ["emissive_glow"] = Prop("boolean", "Enable or disable emissive glow & optical bloom halo on collimator/scope reticles and self-lit surfaces (default true)."),
                        ["fx_shaders"] = Prop("boolean", "Enable or disable specialized FX shaders (lasers, volumetric light cones, trails, sparks, anomaly sprites; default true)."),
                        ["alpha_a2c"] = Prop("boolean", "Enable or disable DX11 hardware Alpha-to-Coverage (A2C) anti-aliasing on alpha-cutout edges (default true)."),
                        ["alpha_mode"] = Prop("string", "Override 3D alpha rendering mode: 'auto' (0), 'opaque' (1), 'cutout' (2), or 'soft' (3)."),
                        ["alpha_cutoff"] = Prop("number", "Alpha cutout threshold (0.0 to 0.95, default 0.35)."),
                        ["alpha_opacity"] = Prop("number", "Master opacity scale (0.05 to 1.0, default 1.0) for transparent/FX/soft-blended surfaces."),
                        ["alpha_edge_smooth"] = Prop("number", "Alpha edge smoothing width (0.25 to 2.0, default 1.0) for A2C derivative AA and soft blending."),
                        ["alpha_angle_fade"] = Prop("number", "Grazing-angle alpha fade intensity (0.0 to 1.0, default 0.0) for flat foliage/decal/FX cards."),
                        ["msaa_samples"] = Prop("integer", "Live DX11 MSAA sample count: 1 (Off), 2, 4, or 8."),
                        ["alpha_fx_bar"] = Prop("boolean", "Show or hide the collapsible Alpha / FX / AA Studio bar in the 3D viewport."),
                        ["reset_alpha_fx"] = Prop("boolean", "Reset all FX Shaders, Alpha, A2C & MSAA settings to recommended defaults."),
                        ["detach_model"] = Prop("boolean", "Detach any currently attached secondary model."),
                        ["alpha"] = Prop("boolean", "Toggle 2D texture alpha transparency."),
                        ["image_zoom"] = Prop("number", "Set 2D texture zoom factor (0.25 to 16.0, or <= 0 to fit to view)."),
                        ["image_channel"] = Prop("string", "2D texture channel mode: 'rgba', 'rgb', 'r', 'g', 'b', or 'a' (or 0..5)."),
                        ["image_mip"] = Prop("integer", "2D texture mipmap level (0 = full resolution)."),
                        ["audio_play"] = Prop("boolean", "Start or pause audio playback in SoundPanel."),
                        ["audio_stop"] = Prop("boolean", "Stop audio playback and reset playhead to 0."),
                        ["audio_seek"] = Prop("number", "Seek audio playhead to exact time in seconds."),
                        ["audio_volume"] = Prop("number", "Set audio volume (0.0 to 1.0)."),
                        ["audio_mute"] = Prop("boolean", "Mute or unmute audio playback."),
                        ["audio_auto_play"] = Prop("boolean", "Toggle Auto-Play when selecting sounds."),
                        ["text_hex_mode"] = Prop("boolean", "Switch TextPreviewPanel between Text (false) and Hex+ASCII (true)."),
                        ["text_find"] = Prop("string", "Find next occurrence of substring in TextPreviewPanel."),
                        ["lod"] = Prop("integer", "Switch 3D model LOD (0, 1, or 2) while preserving skeleton, animation, and camera."),
                        ["texture_mip_global"] = Prop("integer", "Global target mipmap resolution for 3D model textures: 0=Auto(Max), 2048, 1024, 512, 256, or 128."),
                        ["texture_mip_fallback"] = Prop("integer", "Fallback mipmap resolution for textures lacking texture_mip_global: 0=Max Available (Nearest Lower), 1024, 512, 256, or 128."),
                        ["texture_mip_sync_bump"] = Prop("boolean", "Sync companion bump/normal maps to their parent albedo texture mipmap (true) or control separately (false)."),
                        ["texture_mip_override_name"] = Prop("string", "Normalized texture name to override individually (pair with texture_mip_override_dim)."),
                        ["texture_mip_override_dim"] = Prop("integer", "Explicit per-texture mipmap dimension (0 = inherit global/fallback, or 2048/1024/512/256/128)."),
                        ["reset_texture_mip_overrides"] = Prop("boolean", "Clear all per-texture manual mipmap overrides."),
                        ["texture_export_all_mips"] = Prop("boolean", "Export all available mipmaps per texture (mutually exclusive with texture_export_selected_mip_only)."),
                        ["texture_export_selected_mip_only"] = Prop("boolean", "Export only the currently selected mipmap per texture."),
                        ["texture_export_fallback_lower_mip"] = Prop("boolean", "When texture_export_selected_mip_only=true, fall back to a lower mipmap if the requested higher one is missing (false = skip missing)."),
                        ["motion_index"] = Prop("integer", "Select animation motion by index (-1 for bind pose)."),
                        ["motion_name"] = Prop("string", "Select animation motion by name (case-insensitive exact or substring match)."),
                        ["play_anim"] = Prop("boolean", "Start or stop animation playback."),
                        ["anim_time"] = Prop("number", "Seek animation to exact time in seconds and render frame."),
                        ["reset_camera"] = Prop("boolean", "Reset 3D camera to default iso framing fitting the entire model."),
                        ["focus"] = Prop("boolean", "Re-focus and frame the entire current 3D model (all 8 AABB corners) inside the viewport."),
                        ["focus_face"] = Prop("boolean", "Auto-detect live face/head 3D bounds and frame the face front-on."),
                        ["face_preset"] = Prop("string", "Auto-detect live face/head bounds and frame from a face-relative angle: 'front', '34_left', '34_right', 'left', 'right', 'back', 'up'/'brow', 'down'/'chin', '34_left_up', '34_right_up', '34_left_down', '34_right_down', 'top', 'bottom', or 'current'."),
                        ["show_face_bounds"] = Prop("boolean", "Toggle 3D cyan wireframe overlay showing auto-detected face bounding box and nose-forward vector."),
                        ["preset"] = Prop("string", "Snap 3D camera to a standard view preset fitting the full model: 'iso', 'front', 'back', 'left', 'right', 'top', 'bottom', or any 'face_*' preset."),
                        ["yaw_deg"] = Prop("number", "Set exact orbit Yaw angle in degrees without altering Pitch."),
                        ["pitch_deg"] = Prop("number", "Set exact orbit Pitch angle in degrees (-89.5 to +89.5) without altering Yaw."),
                        ["step_yaw_deg"] = Prop("number", "Increment exact orbit Yaw by delta degrees (e.g. 0.1, 1, 5, 15) with 0.0 deg Pitch drift."),
                        ["step_pitch_deg"] = Prop("number", "Increment exact orbit Pitch by delta degrees (e.g. 0.1, 1, 5, 15) with 0.0 deg Yaw drift."),
                        ["angle_step_deg"] = Prop("number", "Set UI/keyboard precision angle step size in degrees (e.g. 0.1, 1, 5, 15)."),
                        ["camera_distance"] = Prop("number", "Set exact orbit camera distance in meters."),
                        ["orbit_dx"] = Prop("number", "Horizontal orbit delta in pixels."),
                        ["orbit_dy"] = Prop("number", "Vertical orbit delta in pixels."),
                        ["zoom_delta"] = Prop("number", "Zoom delta (positive = zoom in, negative = zoom out)."),
                        ["pan_dx"] = Prop("number", "Horizontal pan delta in pixels."),
                        ["pan_dy"] = Prop("number", "Vertical pan delta in pixels."),
                        ["fly_right"] = Prop("number", "Fly-camera strafe right distance in world units."),
                        ["fly_up"] = Prop("number", "Fly-camera elevate up distance in world units."),
                        ["fly_forward"] = Prop("number", "Fly-camera forward distance in world units.")
                    }),

                Tool("settings_get",
                    "Returns current MEXSettings (extraction, MCP, and UI settings)."),

                Tool("settings_update",
                    "Updates MEXSettings in memory and optionally saves settings.mex.",
                    new Dictionary<string, object> {
                        ["model_format"] = Prop("string", "Model export format: 'Obj' or 'Fbx'."),
                        ["model_save_with_anims"] = Prop("boolean", "Export animations with FBX."),
                        ["model_anims_separate"] = Prop("boolean", "Export animations into separate @anim.fbx files."),
                        ["model_save_with_textures"] = Prop("boolean", "Export textures alongside model."),
                        ["model_exclude_collision"] = Prop("boolean", "Exclude collision geometry."),
                        ["model_save_surface_set"] = Prop("boolean", "Save full surface texture set."),
                        ["model_save_lods"] = Prop("boolean", "Also export LOD1/LOD2 models."),
                        ["model_scale_mode"] = Prop("string", "Export coordinate scale mode: 'Meters' (1:1, default), 'Centimeters' (x100 for Unreal/Maya/Max), or 'Legacy10x' (old MetroEX x10)."),
                        ["model_relative_tex_paths"] = Prop("boolean", "Write portable relative texture filenames in FBX and MTL (default true)."),
                        ["model_export_locators"] = Prop("boolean", "Export skeleton loc_* locators and aux_bones as FBX Null/Empty nodes (default true)."),
                        ["model_export_uv1_vao"] = Prop("boolean", "Export uv1 and Vertex AO (VAO) vertex color layers into FBX (default true)."),
                        ["model_bake_pose_obj"] = Prop("boolean", "Bake active viewport pose into exported OBJ geometry (default false)."),
                        ["model_apply_base_face_pose"] = Prop("boolean", "Apply character Chunk 34 default face_idle_* pose as facial rest pose in FBX/OBJ (default true)."),
                        ["texture_format"] = Prop("string", "Texture export format: 'Dds', 'LegacyDds', 'Tga', or 'Png'."),
                        ["texture_export_all_mips"] = Prop("boolean", "Export all available mipmaps per texture."),
                        ["texture_export_selected_mip_only"] = Prop("boolean", "Export only the selected mipmap resolution."),
                        ["texture_export_fallback_lower_mip"] = Prop("boolean", "Fall back to lower mipmap when selected higher mipmap is missing."),
                        ["bump_export_mode"] = Prop("string", "4A _bump conversion mode: 'NormalAndPbr' (default), 'NormalOnly', 'NormalPbrAndRaw', or 'RawOnly'."),
                        ["normal_map_convention"] = Prop("string", "Tangent-space Normal Map Y orientation: 'OpenGL' (+Y up: Blender/Maya/Unity, default) or 'DirectX' (-Y down: Unreal/3ds Max/4A)."),
                        ["roughness_formula"] = Prop("string", "Roughness derivation from 4A _bump R (scurve) & G (gloss): 'PbrCalibrated' (default, damps matte low-G concrete) or 'StrictInvertR' (lossless 1 - R ignoring G)."),
                        ["bump_normal_strength_pct"] = Prop("integer", "Normal map relief strength multiplier in percent (25..300, default 100 = authentic 4A *_bump.bin bump_height)."),
                        ["pbr_export_roughness"] = Prop("boolean", "Export derived _roughness map in PBR modes (default true)."),
                        ["pbr_export_specular"] = Prop("boolean", "Export lossless G channel as _specular map in PBR modes (default true)."),
                        ["pbr_export_height"] = Prop("boolean", "Export lossless A channel as _height map in PBR modes (default true)."),
                        ["raw_export_include_textures"] = Prop("boolean", "Include unconverted raw textures during 'Extract folder...' raw export (default true)."),
                        ["folder_skip_aux_mesh_files"] = Prop("boolean", "Skip redundant standalone .mesh sub-files when extracting model folders with conversion (default true)."),
                        ["folder_attachments_mode"] = Prop("string", "Model attachments export mode (applies to single models, folders, and filtered exports): 'Off', 'ViewportOrDefault' (viewport active modules for open model, canonical defaults otherwise), 'CanonicalDefault', or 'AllCompatible'."),
                        ["preserve_archive_paths"] = Prop("boolean", "Mirror archive folder hierarchy under one root directory for both single-model and folder exports (default false)."),
                        ["folder_deduplicate_skeleton_anims"] = Prop("boolean", "Share skeleton animations into _anims_<skeleton>\\ (+ _face\\) skipping existing clips on disk (default true)."),
                        ["anim_clip_content_filter"] = Prop("string", "Filter exported skeleton clip categories: 'All' (default), 'BodyOnly', or 'FaceOnly'."),
                        ["facefx_include_head_bone"] = Prop("boolean", "Include FaceFX procedural head nods (bip01_head) in FaceFX export (default false for clean face-only NLA)."),
                        ["facefx_export_audio"] = Prop("boolean", "Export companion FaceFX voice audio (.ogg/.wav) beside FBX (default true)."),
                        ["texture_mip_global"] = Prop("integer", "Default global texture mipmap target (0=Auto, 2048, 1024, 512, 256, 128)."),
                        ["texture_mip_fallback"] = Prop("integer", "Default missing-tier fallback mipmap (0=Max Available, 1024, 512, 256, 128)."),
                        ["texture_mip_sync_bump"] = Prop("boolean", "Sync bump map mipmap selection with parent albedo."),
                        ["sound_format"] = Prop("string", "Sound export format: 'Ogg' or 'Wav'."),
                        ["sound_sample_rate_mode"] = Prop("string", "WAV output sample rate: 'Original', 'Hz48000', 'Hz44100', or 'Hz22050'."),
                        ["sound_channel_mode"] = Prop("string", "WAV channel layout: 'Original', 'Mono', or 'Stereo'."),
                        ["sound_bit_depth"] = Prop("string", "WAV sample format: 'Pcm16', 'Pcm24', or 'Float32'."),
                        ["sound_normalize_mode"] = Prop("string", "WAV peak normalization: 'Off', 'PeakMinus1dB', 'PeakMinus3dB', or 'PeakMinus6dB'."),
                        ["sound_remove_dc_offset"] = Prop("boolean", "Remove DC offset before WAV encoding (default false)."),
                        ["sound_trim_silence"] = Prop("boolean", "Trim leading/trailing silence below -55 dB on standalone WAV exports (ignored on FaceFX companion audio to keep lip-sync timing locked)."),
                        ["ask_every_time"] = Prop("boolean", "Prompt settings dialog before export."),
                        ["deep_collapse_tree"] = Prop("boolean", "Recursively collapse subfolders when collapsing a parent folder in Explorer."),
                        ["auto_play_animations"] = Prop("boolean", "Automatically play animation when selected in the Inspector Motions list."),
                        ["use_patched_motions"] = Prop("boolean", "Enable or disable local patched legacy 2010 motions overlay (patches\\m33_legacy_motions\\)."),
                        ["metro2033_path"] = Prop("string", "Saved path to original Metro 2033 (2010) install or unpacked content_33 folder."),
                        ["only_deadzone_affected"] = Prop("boolean", "Only rebuild 30 FPS legacy clips with detected w~=0 dead-zone in Redux Self-Repair mode."),
                        ["ui_language"] = Prop("string", "UI language: 'en' or 'ru'."),
                        ["auto_attach_mods"] = Prop("boolean", "Auto-attach animation-matched modular HUD weapon attachments."),
                        ["enable_hud_gadget_props"] = Prop("boolean", "Auto-show interactive HUD props (worn gasmask, lighter+flame, NVG, wristwatch, grenade, knife)."),
                        ["hide_reload_chamber_shells"] = Prop("boolean", "Simulate empty target chamber/barrel during reload animations on Shambler, Bigun, Duplet, and Revolver."),
                        ["enable_emissive_glow"] = Prop("boolean", "Enable or disable emissive glow on optics reticles, collimators, and self-lit surfaces."),
                        ["enable_fx_shaders"] = Prop("boolean", "Enable or disable custom FX shaders (lasers, light cones, trails, sparks, anomaly sprites)."),
                        ["enable_alpha_to_coverage"] = Prop("boolean", "Enable or disable DX11 hardware Alpha-to-Coverage (A2C) cutout edge smoothing."),
                        ["aa_msaa_samples"] = Prop("integer", "Hardware MSAA sample count (1, 2, 4, or 8)."),
                        ["use_metro_archive_icons"] = Prop("boolean", "Enable or disable dynamic Metro archive stencil icons, workbench silhouettes, steel headers, and D-6 radio terminal art."),
                        ["use_nixie_telemetry"] = Prop("boolean", "Enable or disable glowing Nixie tube digits (font_nixie) on the Dashboard and 3D viewport telemetry bar."),
                        ["save"] = Prop("boolean", "Persist to settings.mex (default false).")
                    }),

                Tool("export_asset",
                    "Exports a VFS file or folder headlessly using ExtractionService (supports raw, dds, legacy_dds, tga, png, surface_set, obj, fbx, motion_fbx, ogg, wav, excel_xml, folder_raw, folder_convert).",
                    new Dictionary<string, object> {
                        ["vfs_path"] = Prop("string", "VFS path of file or folder to export."),
                        ["output_path"] = Prop("string", "Destination file path (or directory for folder/surface_set exports)."),
                        ["format"] = Prop("string", "Export format: raw | dds | legacy_dds | tga | png | surface_set | obj | fbx | model_textures | motion_fbx | ogg | wav | excel_xml | folder_raw | folder_convert."),
                        ["custom_offset"] = Prop("integer", "Optional byte offset for raw sub-chunk extraction (e.g. config.bin chunk)."),
                        ["custom_length"] = Prop("integer", "Optional byte length for raw sub-chunk extraction."),
                        ["motion_index"] = Prop("integer", "Zero-based motion index when format='motion_fbx'."),
                        ["exclude_collision"] = Prop("boolean", "Override collision exclusion for model export."),
                        ["save_with_anims"] = Prop("boolean", "Override saveWithAnims for FBX export."),
                        ["anims_separate"] = Prop("boolean", "Override animsSeparate for FBX export."),
                        ["save_lods"] = Prop("boolean", "Override saveLods for model export."),
                        ["save_with_textures"] = Prop("boolean", "Override saveWithTextures for model export."),
                        ["save_surface_set"] = Prop("boolean", "Override modelSaveSurfaceSet for model export."),
                        ["model_scale_mode"] = Prop("string", "Override coordinate scale mode: 'Meters', 'Centimeters', or 'Legacy10x'."),
                        ["model_relative_tex_paths"] = Prop("boolean", "Override relative texture paths in FBX/MTL."),
                        ["model_export_locators"] = Prop("boolean", "Override exporting loc_* locators and aux_bones into FBX."),
                        ["model_export_uv1_vao"] = Prop("boolean", "Override exporting uv1 and VAO vertex colors into FBX."),
                        ["model_apply_base_face_pose"] = Prop("boolean", "Override applying character Chunk 34 default face_idle_* rest pose in FBX/OBJ (default true)."),
                        ["bake_pose_obj"] = Prop("boolean", "Bake current viewport pose (or evaluated motion_index/time_sec) into OBJ."),
                        ["time_sec"] = Prop("number", "Optional animation timestamp in seconds when bake_pose_obj=true and motion_index is provided."),
                        ["texture_format"] = Prop("string", "Override companion texture format: 'Dds', 'LegacyDds', 'Tga', or 'Png'."),
                        ["texture_export_all_mips"] = Prop("boolean", "Override export-all-mipmaps setting."),
                        ["texture_export_selected_mip_only"] = Prop("boolean", "Override export-selected-mip-only setting."),
                        ["texture_export_fallback_lower_mip"] = Prop("boolean", "Override fallback-to-lower-mip setting."),
                        ["texture_mip_global"] = Prop("integer", "Override global target mipmap resolution (0=Auto, 2048, 1024, 512, 256, 128)."),
                        ["texture_mip_fallback"] = Prop("integer", "Override missing-tier fallback mipmap resolution."),
                        ["bump_export_mode"] = Prop("string", "Override 4A _bump conversion mode: 'NormalAndPbr', 'NormalOnly', 'NormalPbrAndRaw', or 'RawOnly'."),
                        ["normal_map_convention"] = Prop("string", "Override Normal Map Y convention: 'OpenGL' (+Y) or 'DirectX' (-Y)."),
                        ["roughness_formula"] = Prop("string", "Override Roughness formula: 'PbrCalibrated' or 'StrictInvertR'."),
                        ["bump_normal_strength_pct"] = Prop("integer", "Override Normal Map strength multiplier (25..300, default 100)."),
                        ["pbr_export_roughness"] = Prop("boolean", "Override _roughness output toggle."),
                        ["raw_export_include_textures"] = Prop("boolean", "Override including unconverted raw textures during folder_raw export (default true)."),
                        ["folder_skip_aux_mesh_files"] = Prop("boolean", "Override skipping standalone .mesh files during folder_convert export (default true)."),
                        ["folder_attachments_mode"] = Prop("string", "Override model attachments export mode (for single model fbx/obj and folder_convert): 'Off', 'ViewportOrDefault', 'CanonicalDefault', or 'AllCompatible'."),
                        ["viewport_attachment_ids"] = Prop("string", "Optional array of attachment option IDs to export when folder_attachments_mode='ViewportOrDefault' (overrides live viewport snapshot)."),
                        ["model_format"] = Prop("string", "Override target model format during folder_convert export: 'Obj' or 'Fbx'."),
                        ["sound_format"] = Prop("string", "Override sound format during folder_convert / FaceFX companion audio: 'Ogg' or 'Wav'."),
                        ["sound_sample_rate_mode"] = Prop("string", "Override WAV output sample rate: 'Original', 'Hz48000', 'Hz44100', or 'Hz22050'."),
                        ["sound_channel_mode"] = Prop("string", "Override WAV channel layout: 'Original', 'Mono', or 'Stereo'."),
                        ["sound_bit_depth"] = Prop("string", "Override WAV bit depth / format: 'Pcm16', 'Pcm24', or 'Float32'."),
                        ["sound_normalize_mode"] = Prop("string", "Override WAV peak normalization: 'Off', 'PeakMinus1dB', 'PeakMinus3dB', or 'PeakMinus6dB'."),
                        ["sound_remove_dc_offset"] = Prop("boolean", "Override WAV DC-offset removal."),
                        ["sound_trim_silence"] = Prop("boolean", "Override WAV leading/trailing silence trimming (-55 dB; never applied to FaceFX companion voice WAV)."),
                        ["preserve_archive_paths"] = Prop("boolean", "Mirror archive folder path under output_path root for model/folder export."),
                        ["shared_anims_root"] = Prop("string", "Explicit root directory for shared _anims_<skeleton>\\ (+ _face\\) library."),
                        ["anim_clip_content_filter"] = Prop("string", "Filter skeleton clips: 'All', 'BodyOnly', or 'FaceOnly'."),
                        ["folder_deduplicate_skeleton_anims"] = Prop("boolean", "Enable disk-aware _anims_<skeleton>\\ (+ _face\\) sharing."),
                        ["export_shared_skeleton_library"] = Prop("boolean", "For motion_fbx: export directly into shared _anims_<skeleton>\\ (+ _face\\) neutral bind-pose library."),
                        ["skip_existing_shared_clips"] = Prop("boolean", "Skip clips already present on disk in _anims_<skeleton>\\ (default true)."),
                        ["facefx_anim"] = Prop("string", "FaceFX animation name when format='facefx_fbx'."),
                        ["facefx_anim_indices"] = Prop("string", "Array or comma-separated FaceFX animation indices for batch FaceFX export."),
                        ["facefx_anim_names"] = Prop("string", "Array or comma-separated FaceFX animation names for batch FaceFX export."),
                        ["facefx_include_head_bone"] = Prop("boolean", "Include bip01_head head-nod curves in FaceFX / scene FaceFX export (default false)."),
                        ["export_facefx_audio"] = Prop("boolean", "Export companion FaceFX voice audio (.ogg/.wav) beside FBX."),
                        ["separate_files"] = Prop("boolean", "Export motion_fbx / facefx_fbx batch into separate FBX files inside output_path directory."),
                        ["pbr_export_specular"] = Prop("boolean", "Override _specular output toggle."),
                        ["pbr_export_height"] = Prop("boolean", "Override _height output toggle.")
                    },
                    new[] { "vfs_path", "output_path", "format" }),

                Tool("tool_convert_texture",
                    "Converts a TGA/PNG file (or folder of images) into Metro texture files (.512/.1024/.2048).",
                    new Dictionary<string, object> {
                        ["input_path"] = Prop("string", "Path to .tga/.png file or folder."),
                        ["output_base_path"] = Prop("string", "Optional output base path (without extension) for single-file conversion."),
                        ["include_subfolders"] = Prop("boolean", "Recurse into subfolders when input_path is a folder (default false).")
                    },
                    new[] { "input_path" }),

                Tool("tool_convert_localization",
                    "Converts an Excel 2003 XML file back into a binary Metro .lng localization file.",
                    new Dictionary<string, object> {
                        ["xml_path"] = Prop("string", "Input Excel 2003 XML path."),
                        ["output_lng_path"] = Prop("string", "Output .lng file path.")
                    },
                    new[] { "xml_path", "output_lng_path" }),

                Tool("tool_create_archive",
                    "Creates a new Metro .vfx + .vfs0 archive pair from a 'content' folder.",
                    new Dictionary<string, object> {
                        ["content_dir"] = Prop("string", "Path to source content folder."),
                        ["output_vfx_path"] = Prop("string", "Destination .vfx path (e.g. patch_00.vfx).")
                    },
                    new[] { "content_dir", "output_vfx_path" }),

                Tool("tool_modify_archive",
                    "Modifies an existing .vfx archive by appending a new .vfs0 blob replacing matching files.",
                    new Dictionary<string, object> {
                        ["content_dir"] = Prop("string", "Path to source content folder."),
                        ["target_vfx_path"] = Prop("string", "Existing .vfx file path to update."),
                        ["vfs_blob_name"] = Prop("string", "Filename of the new .vfs0 blob (e.g. content_mod.vfs0).")
                    },
                    new[] { "content_dir", "target_vfx_path", "vfs_blob_name" }),

                Tool("tool_repair_legacy_motions",
                    "Detects, repairs, manages, or deletes the non-destructive local patch overlay (<ExeDir>\\patches\\m33_legacy_motions\\) for Metro 2033 (2010) 30 FPS legacy motions.",
                    new Dictionary<string, object> {
                        ["action"] = Prop("string", "Action: 'status' (default), 'scan', 'repair', or 'delete'."),
                        ["mode"] = Prop("string", "Repair mode: 'redux_self_repair' (default, works directly on Redux) or 'metro_2033_2010' (reads raw int16 from original Metro 2033 VFI/UPK or unpacked content_33)."),
                        ["metro2033_path"] = Prop("string", "Optional path to original Metro 2033 (2010) folder (auto-discovers Steam install if omitted in metro_2033_2010 mode)."),
                        ["only_deadzone_affected"] = Prop("boolean", "Only repair clips with detected w~=0 dead-zone in redux_self_repair mode (default true)."),
                        ["scope_folder"] = Prop("string", "Optional VFS motions subfolder scope (default 'content\\motions\\')."),
                        ["name_filter"] = Prop("string", "Optional case-insensitive substring filter on motion path (useful for fast targeted tests)."),
                        ["output_dir"] = Prop("string", "Optional custom output directory (defaults to <ExeDir>\\patches\\m33_legacy_motions\\)."),
                        ["clean_rebuild"] = Prop("boolean", "Atomically replace existing patch cache on rebuild (default true)."),
                        ["activate_overlay"] = Prop("boolean", "Enable virtual patch overlay immediately after repair (default true).")
                    })
            };
        }

        public static List<Dictionary<string, object>> GetResources() {
            return new List<Dictionary<string, object>> {
                new Dictionary<string, object> {
                    ["uri"] = "metroex://state",
                    ["name"] = "Application State",
                    ["description"] = "Live JSON snapshot of MetroEX application state, viewer state, metrics, and settings.",
                    ["mimeType"] = "application/json"
                },
                new Dictionary<string, object> {
                    ["uri"] = "metroex://logs/recent",
                    ["name"] = "Recent Telemetry Logs",
                    ["description"] = "Most recent 200 structured log entries from MetroEX TelemetryLog.",
                    ["mimeType"] = "application/json"
                },
                new Dictionary<string, object> {
                    ["uri"] = "metroex://vfs/summary",
                    ["name"] = "VFS Summary",
                    ["description"] = "Loaded VFX archive metadata, game version, file counts, and databases status.",
                    ["mimeType"] = "application/json"
                }
            };
        }
    }
}
