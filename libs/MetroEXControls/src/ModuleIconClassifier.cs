using System;
using System.IO;

namespace MetroEXControls {
    /// <summary>
    /// 30 visually distinct unified-palette module subgroup icons + WeaponAuto (ui_attachments.1024c).
    /// Covers 100% of all 268 human/mutant character module stems and all 105 HUD weapon/grenade/sim items.
    /// </summary>
    public enum ModuleIconKind {
        WeaponAuto = 0,

        // 1. HumanHeadgear (3 subgroups)
        HelmetGasmask = 1,
        HelmetCombat = 2,
        HatCap = 3,

        // 2. HumanFaceMask (4 subgroups)
        Gasmask = 4,
        NightVision = 5,
        Goggles = 6,
        FaceMask = 7,

        // 3. HumanArmor (3 subgroups)
        ArmorTorso = 8,
        ArmorLimb = 9,
        ArmorShield = 10,

        // 4. HumanBackGear (3 subgroups)
        Backpack = 11,
        OxygenTank = 12,
        Radio = 13,

        // 5. HumanPouches & Tactical Gear (15 subgroups)
        GasmaskFilter = 14,
        Medkit = 15,
        KnifeMelee = 16,
        AmmoBandolier = 17,
        Quiver = 18,
        Arrow = 19,
        GrenadeBelt = 20,
        Flashlight = 21,
        Lighter = 22,
        Dynamo = 23,
        Holster = 24,
        FlaskCanteen = 25,
        MapCase = 26,
        ToolGear = 27,
        PouchBag = 28,

        // 6. MutantArmor (2 subgroups)
        MutantCarapace = 29,
        MutantOrganic = 30
    }

    /// <summary>
    /// Deterministic classifier mapping any attachment's category, option ID, and .model path
    /// to its exact ModuleIconKind subgroup.
    /// </summary>
    public static class ModuleIconClassifier {
        // Mirrors mex::WeaponAttachCategory enum values in WeaponAttachmentCatalog.h
        private const int CatHudGadget     = 9;
        private const int CatReloadSim     = 10;
        private const int CatMutantArmor   = 11;
        private const int CatArmorBreakSim = 12;
        private const int CatHumanHeadgear = 13;
        private const int CatHumanFaceMask = 14;
        private const int CatHumanArmor    = 15;
        private const int CatHumanBackGear = 16;
        private const int CatHumanPouches  = 17;

        public static bool IsGasmaskOption(int categoryId, string optionId, string modelVfsPath) {
            if (categoryId != CatHumanFaceMask) return false;
            string s = ExtractStem(optionId, modelVfsPath);
            if (s.Contains("filter") || s.Contains("shlem_gasmask")) return false;
            return s.Contains("gasmask") || s.Contains("gas_mask") || s.Contains("resperator") || s.Contains("respirator");
        }

        public static ModuleIconKind Classify(int categoryId, string optionId, string modelVfsPath, ModuleIconGroup fallbackGroup) {
            string idLow = (optionId ?? string.Empty).ToLowerInvariant();
            string stem = ExtractStem(optionId, modelVfsPath);

            // Simulation & HUD Gadget rows
            if (categoryId == CatReloadSim || idLow == "sim_empty_reload") {
                return ModuleIconKind.AmmoBandolier;
            }
            if (categoryId == CatArmorBreakSim || idLow == "sim_break_armor") {
                return ModuleIconKind.MutantCarapace;
            }
            if (categoryId == CatHudGadget || idLow.StartsWith("hud_grenade_")) {
                return ModuleIconKind.GrenadeBelt;
            }

            // Weapon attachment categories (0..8) -> ui_attachments.1024c
            if (categoryId < CatHudGadget && fallbackGroup == ModuleIconGroup.Weapon) {
                return ModuleIconKind.WeaponAuto;
            }

            // Mutant armor & organic appendages
            if (categoryId == CatMutantArmor || fallbackGroup == ModuleIconGroup.MutantArmor) {
                if (stem.Contains("fins") || stem.Contains("trapochki")) {
                    return ModuleIconKind.MutantOrganic;
                }
                return ModuleIconKind.MutantCarapace;
            }

            // 1. HumanHeadgear
            if (categoryId == CatHumanHeadgear) {
                if (stem.Contains("shlem_gasmask")) {
                    return ModuleIconKind.HelmetGasmask;
                }
                if (stem.Contains("helm") || stem.Contains("hlem") || stem.Contains("shlem") || stem.Contains("kaska")) {
                    return ModuleIconKind.HelmetCombat;
                }
                return ModuleIconKind.HatCap;
            }

            // 2. HumanFaceMask
            if (categoryId == CatHumanFaceMask) {
                if (stem.Contains("nightvision") || stem.Contains("night_vision") || stem.Contains("nvg")) {
                    return ModuleIconKind.NightVision;
                }
                if (stem.Contains("gasmask") || stem.Contains("gas_mask") || stem.Contains("resperator") || stem.Contains("respirator")) {
                    return ModuleIconKind.Gasmask;
                }
                if (stem.Contains("glasses") || stem.Contains("glasess") || stem.Contains("ochki") || stem.Contains("goggle")) {
                    return ModuleIconKind.Goggles;
                }
                return ModuleIconKind.FaceMask;
            }

            // 3. HumanArmor
            if (categoryId == CatHumanArmor) {
                if (stem.Contains("shield")) {
                    return ModuleIconKind.ArmorShield;
                }
                if (stem.Contains("wpn_armor_04") || stem.Contains("wpn_armor_06") ||
                    stem.Contains("_sh_l") || stem.Contains("_sh_r") ||
                    stem.Contains("_arm_l") || stem.Contains("_arm_r") ||
                    stem.Contains("_r_sh") || stem.Contains("_l_th") ||
                    stem.Contains("shoulder") || stem.Contains("shoulers") ||
                    stem.Contains("forearm") || stem.Contains("wrist") ||
                    stem.Contains("knee_pad") || stem.Contains("nakolen") ||
                    stem.Contains("naplechnik") || stem.Contains("calf") ||
                    stem.Contains("hand_armor") || stem.Contains("arm_armor") ||
                    stem.Contains("leg_armor") || stem.Contains("protez")) {
                    return ModuleIconKind.ArmorLimb;
                }
                return ModuleIconKind.ArmorTorso;
            }

            // 4. HumanBackGear
            if (categoryId == CatHumanBackGear) {
                if (stem.Contains("oxygen") || stem.Contains("balon") || stem.Contains("ballon")) {
                    return ModuleIconKind.OxygenTank;
                }
                if (stem.Contains("radio") || stem.Contains("transmitter") || stem.Contains("megafon")) {
                    return ModuleIconKind.Radio;
                }
                return ModuleIconKind.Backpack;
            }

            // 5. HumanPouches & Tactical Gear (plus cross-category safety checks)
            if (stem.Contains("filter")) {
                return ModuleIconKind.GasmaskFilter;
            }
            if (stem.Contains("nightvision") || stem.Contains("night_vision") || stem.Contains("nvg")) {
                return ModuleIconKind.NightVision;
            }
            if (stem.Contains("medkit") || stem.Contains("badages") || stem.Contains("bandage") || stem.Contains("poviazka_med")) {
                return ModuleIconKind.Medkit;
            }
            if (stem.Contains("knife") || stem.Contains("knive") || stem.Contains("machete") ||
                stem.Contains("dubinka") || stem.Contains("topor")) {
                return ModuleIconKind.KnifeMelee;
            }
            if (stem.Contains("quiver") || stem.Contains("colchan")) {
                return ModuleIconKind.Quiver;
            }
            if (stem.Contains("arrow")) {
                return ModuleIconKind.Arrow;
            }
            if (stem.Contains("grenade")) {
                return ModuleIconKind.GrenadeBelt;
            }
            if (stem.Contains("torch") || stem.Contains("fonar")) {
                return ModuleIconKind.Flashlight;
            }
            if (stem.Contains("lighter")) {
                return ModuleIconKind.Lighter;
            }
            if (stem.Contains("dynamo")) {
                return ModuleIconKind.Dynamo;
            }
            if (stem.Contains("cobura") || stem.Contains("holster")) {
                return ModuleIconKind.Holster;
            }
            if (stem.Contains("flask") || stem.Contains("termos")) {
                return ModuleIconKind.FlaskCanteen;
            }
            if (stem.Contains("planshet") || stem.Contains("map_")) {
                return ModuleIconKind.MapCase;
            }
            if (stem.Contains("shovel") || stem.Contains("hammer") || stem.Contains("rope") || stem.Contains("whip")) {
                return ModuleIconKind.ToolGear;
            }
            if (stem.Contains("ammo") || stem.Contains("bullet") || stem.Contains("big_box")) {
                return ModuleIconKind.AmmoBandolier;
            }
            if (stem.Contains("oxygen") || stem.Contains("balon") || stem.Contains("ballon")) {
                return ModuleIconKind.OxygenTank;
            }
            if (stem.Contains("radio") || stem.Contains("transmitter") || stem.Contains("megafon")) {
                return ModuleIconKind.Radio;
            }
            if (stem.Contains("namordnik")) {
                return ModuleIconKind.FaceMask;
            }
            if (stem.Contains("nakolen") || stem.Contains("naplechnik") || stem.Contains("protez") || stem.Contains("shoulers")) {
                return ModuleIconKind.ArmorLimb;
            }
            if (stem.Contains("rukzak") || stem.Contains("backpack") || stem.Contains("rucksack")) {
                return ModuleIconKind.Backpack;
            }

            if (categoryId == CatHumanPouches) {
                return ModuleIconKind.PouchBag;
            }

            return (fallbackGroup == ModuleIconGroup.Weapon)
                ? ModuleIconKind.WeaponAuto
                : ModuleIconKind.PouchBag;
        }

        private static string ExtractStem(string optionId, string modelVfsPath) {
            if (!string.IsNullOrEmpty(modelVfsPath)) {
                try {
                    string fn = Path.GetFileNameWithoutExtension(modelVfsPath);
                    if (!string.IsNullOrEmpty(fn)) {
                        return fn.ToLowerInvariant();
                    }
                } catch { }
            }
            return (optionId ?? string.Empty).ToLowerInvariant();
        }
    }
}
