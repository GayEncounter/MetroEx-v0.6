#!/usr/bin/env python3
"""Offline read-only generator that mines D:\\Projects\\ReduxSDK\\content (levels + groups)
and emits compact, zero-asset C++ metadata table src/metro/CharacterModulesData.inl
mapping Metro 2033 / Last Light Redux dynamic human NPCs & armored mutants to their
authentic 4A Engine attached modules (relative .model path, bone/locator, 12-float att_offset,
category, exclusivity, canonical kit flag, and localized RU/EN display names).

Strictly read-only on ReduxSDK; zero copyrighted meshes or textures are copied.
"""

from __future__ import annotations

import re
import struct
from collections import Counter, defaultdict
from pathlib import Path

SDK_ROOT = Path(r"D:\Projects\ReduxSDK\content")
OUT_INL = Path(r"D:\Tools\MetroEx\MetroEx_Git\src\metro\CharacterModulesData.inl")

# Categories matching mex::WeaponAttachCategory enum names
CAT_HEADGEAR = "HumanHeadgear"
CAT_FACEMASK = "HumanFaceMask"
CAT_ARMOR    = "HumanArmor"
CAT_BACKGEAR = "HumanBackGear"
CAT_POUCHES  = "HumanPouches"
CAT_MUTANT   = "MutantArmor"


def decode_lua_float(tok: str) -> float:
    tok = tok.strip().strip('"').strip("'")
    if not tok:
        return 0.0
    if tok.isdigit() and len(tok) >= 8:
        u = int(tok)
        if 0 <= u <= 0xFFFFFFFF:
            f = struct.unpack("<f", struct.pack("<I", u))[0]
            if abs(f) < 1e6:
                return f
    try:
        return float(tok)
    except Exception:
        return 0.0


def strip_preset(vis: str) -> str:
    return vis.split("@")[0].strip().replace("/", "\\").lower()


# Fast entity parser for 4A Engine SDK Lua files
RE_ENT_MAP = re.compile(r"^\t([A-Za-z0-9_]+)\s*=\s*create_section\s*\{", re.M)
RE_ENT_GRP = re.compile(r"^\t\t\t([A-Za-z0-9_]+)\s*=\s*create_section\s*\{", re.M)


def parse_lua_entities(txt: str, is_group: bool):
    ents_by_id = {}
    ents_by_guid = {}
    pat = RE_ENT_GRP if is_group else RE_ENT_MAP
    tab = "\t\t\t\t" if is_group else "\t\t"
    re_id    = re.compile(r"^" + tab + r"id\s*=\s*(\d+)\s*,", re.M)
    re_pid   = re.compile(r"^" + tab + r"parent_id\s*=\s*(\d+)\s*,", re.M)
    re_vis   = re.compile(r"^" + tab + r'visual\s*=\s*"([^"]*)"', re.M)
    re_cls   = re.compile(r"^" + tab + r'class\s*=\s*"([^"]*)"', re.M)
    re_bone  = re.compile(r"^" + tab + r'att_bone_id\s*=\s*"([^"]*)"', re.M)
    re_off   = re.compile(r"^" + tab + r"att_offset\s*=\s*create_section\s*\{([^}]+)\}", re.M | re.S)
    re_sguid = re.compile(r'self_guid\s*=\s*"([^"]+)"')
    re_pguid = re.compile(r'parent_guid\s*=\s*"([^"]+)"')

    starts = [m.start() for m in pat.finditer(txt)]
    starts.append(len(txt))
    for i in range(len(starts) - 1):
        blk = txt[starts[i]:starts[i + 1]]
        if "visual =" not in blk:
            continue
        m_vis = re_vis.search(blk)
        if not m_vis:
            continue
        vis = m_vis.group(1).replace("\\\\", "\\").replace("/", "\\").lower()
        m_id   = re_id.search(blk)
        m_pid  = re_pid.search(blk)
        m_cls  = re_cls.search(blk)
        m_bone = re_bone.search(blk)
        m_off  = re_off.search(blk)
        m_sg   = re_sguid.search(blk)
        m_pg   = re_pguid.search(blk)
        off_vals = None
        if m_off:
            toks = [t.strip() for t in m_off.group(1).split(",") if t.strip()]
            if len(toks) == 12:
                off_vals = [decode_lua_float(t) for t in toks]
        rec = {
            "id": int(m_id.group(1)) if m_id else -1,
            "parent_id": int(m_pid.group(1)) if m_pid else 65535,
            "self_guid": m_sg.group(1) if m_sg else "",
            "parent_guid": m_pg.group(1) if m_pg else "",
            "class": m_cls.group(1) if m_cls else "",
            "visual": vis,
            "att_bone": (m_bone.group(1) if m_bone else "").strip(),
            "att_offset": off_vals,
        }
        if rec["id"] >= 0:
            ents_by_id[rec["id"]] = rec
        if rec["self_guid"]:
            ents_by_guid[rec["self_guid"]] = rec
    return ents_by_id, ents_by_guid


# Blacklisted non-wearable/dev/joke props
EXCLUDE_CHILD_TOKENS = (
    "sigara", "aqf_dummy", "aqua_female_spit", "arahi\\arahi", "cocoon",
    "bio_kolonna", "bio_sharik", "biomasa_hobot", "demon\\demon",
    "guitar", "balalaika", "book", "chair", "table", "bottle_hand",
    "lighter_flame", "npc_civilian_02_light", "npc_civilian_02_botle",
    "dummy", "test_", "box_test", "glass_", "lamp_kerosinka", "mug_", "cup_",
    "plate_soup", "armory_molot",
)

EXCLUDE_BONE_TOKENS = (
    "finger", "ik_right_hand", "ik_left_hand", "l_hand", "r_hand", "wpn_hand",
)

# Canonical clean monster whitelist (excluding aqua_male_small / aqua_female hand-crafted with break physics;
# we still include aqua_male extra dorsal shells & arahind / arahind_notail / big_mother!)
ALLOWED_MONSTER_PARENTS = {
    "dynamic\\monsters\\arahind\\arahind",
    "dynamic\\monsters\\arahind\\arahind_notail",
    "dynamic\\monsters\\big_mother\\big_mother",
    "dynamic\\monsters\\aqua_male\\aqua_male",
}


def is_valid_human_wearable(cvis: str, bone: str, cls: str) -> bool:
    if not bone:
        return False
    bl = bone.lower()
    if bl == "bip01" or any(b in bl for b in EXCLUDE_BONE_TOKENS):
        return False
    if cls.startswith("WEAPON") or cls == "AMMO":
        return False
    if "dynamic\\wpn\\" in cvis or "dynamic\\hud\\" in cvis or "dynamic\\monsters\\" in cvis:
        return False
    if any(bad in cvis for bad in EXCLUDE_CHILD_TOKENS):
        return False
    if "objects\\equipment\\" in cvis:
        return True
    if "ataches" in cvis or "npc_hat_" in cvis or "weld_helmet" in cvis or "stalker_helm" in cvis or "drezina_bronya_shield" in cvis:
        return True
    if any(k in cvis for k in (
        "helmet", "helm", "shlem", "kaska", "gasmask", "mask", "armor", "plate",
        "hat", "beret", "ushanka", "bag", "rukzak", "rucksack", "pouch", "poket",
        "podsumok", "balon", "oxygen", "visor", "nvg", "nightvision", "radio",
        "vorotnik", "nakolenik", "knee_pad", "poviazka", "cobura", "flask", "machete",
        "knive", "knife", "planshet", "quiver", "colchan", "resperator", "glasess",
        "glasses", "bullet", "grenade_holder", "medkit", "filter", "shovel", "whip",
        "act_vorot", "nosok", "rus_cape", "nem_kape", "termos",
    )):
        return True
    return False


def is_valid_monster_module(pvis: str, cvis: str, bone: str) -> bool:
    if pvis not in ALLOWED_MONSTER_PARENTS or not bone:
        return False
    if any(bad in cvis for bad in EXCLUDE_CHILD_TOKENS):
        return False
    # For aqua_male, aqua_male_head is already hand-crafted with crack/break animation; keep shells & swamp fins/rags
    if pvis == "dynamic\\monsters\\aqua_male\\aqua_male":
        if cvis.endswith("aqua_male_head"):
            return False
        return ("aqua_male_sh" in cvis) or ("fins" in cvis) or ("trapochki" in cvis)
    # For arahind & arahind_notail & big_mother: keep all carapace/helmet/plate/tail/shoulderpad models
    return "dynamic\\monsters\\" in cvis


def classify_human_category(cvis: str, bone: str) -> tuple[str, bool]:
    """Returns (category_enum_name, exclusive_in_category)."""
    name = cvis.split("\\")[-1].lower()
    bl = bone.lower()

    # Face masks / gasmasks / goggles / NVG
    if any(k in name for k in ("gasmask", "mask", "resperator", "glasess", "glasses", "nightvision", "night_vision", "nvg", "visor", "ochki")):
        if "shlem_gasmask" in name:
            return (CAT_HEADGEAR, True)
        if "filter" in name:
            return (CAT_POUCHES, False)
        return (CAT_FACEMASK, True)

    # Helmets / hats / caps / hoods
    if any(k in name for k in ("helmet", "helm", "hlem", "shlem", "kaska", "hat", "cap", "cape", "kape", "kepka", "shapk", "bandana", "pilotka", "furajk", "beret", "ushanka", "nosok")):
        return (CAT_HEADGEAR, True)

    # Backpacks / oxygen tanks / radios
    if any(k in name for k in ("backpack", "rukzak", "rucksack", "balon", "oxygen")):
        return (CAT_BACKGEAR, True)
    if any(k in name for k in ("radio", "transmitter")):
        return (CAT_BACKGEAR, False)

    # Body / limb armor plates
    if any(k in name for k in (
        "armor", "plate", "torso_front", "_sh_l", "_sh_r", "_arm_l", "_arm_r",
        "wrist", "shoulder", "belly", "leg_armor", "side_armor", "vorotnik",
        "act_vorot", "knee_pad", "nakolenik", "shield", "forearm", "_l_th", "_r_sh",
        "att_u_f", "att_u_b", "att_u_",
    )):
        return (CAT_ARMOR, False)

    # Head-mounted torch
    if "torch" in name and "head" in bl:
        return (CAT_HEADGEAR, False)

    return (CAT_POUCHES, False)


# Curated clean EN/RU names for the most frequent Metro equipment & monster module filenames
NAME_MAP = {
    # Heavy Nazi / Reich
    "chr_heavy_nazzi_helmet":      ("Heavy Reich Helmet",           "Тяжёлый шлем Рейха"),
    "chr_heavy_nazzi_mask":        ("Heavy Armored Mask",           "Бронемаска тяжёлого бойца"),
    "chr_heavy_nazzi_torso_front": ("Front Torso Armor Plate",      "Нагрудная бронеплита"),
    "chr_heavy_nazzi_sh_l":        ("Heavy Shoulder Pauldron",      "Тяжёлый наплечник"),
    "chr_heavy_nazzi_sh_r":        ("Heavy Armor Shield Plate",     "Бронещиток (ключица/голень)"),
    "chr_heavy_nazzi_arm_l":       ("Heavy Forearm Guard",          "Тяжёлый наруч"),
    "chr_heavy_nazzi_arm_r":       ("Heavy Forearm Guard (R)",      "Тяжёлый наруч (прав.)"),
    "heavy_hand_armor":            ("Heavy Shoulder Armor",         "Тяжёлый наплечник"),
    "heavy_arm_armor":             ("Heavy Limb Armor",             "Бронещиток конечности"),
    "heavy_armor_neck":            ("Heavy Neck Guard",             "Броневоротник (тяж.)"),
    "kepka_02":                    ("Field Cap 2",                  "Полевая кепка 2"),
    "att_gasmask_01_mustdie":      ("Gasmask (Type 1, No Filter)",  "Противогаз (тип 1, без фильтра)"),
    "chr_soldier_gasmask":         ("Soldier Gasmask",              "Противогаз солдата"),
    "gas_mask_01a":                ("Gasmask (Type 1A)",            "Противогаз (тип 1А)"),
    "chr_soldier_helm_no_glass":   ("Soldier Helmet (Open)",        "Шлем солдата (без стекла)"),
    "driver_glasses_02_bighead":   ("Driver Goggles",               "Защитные очки водителя"),
    "chr_soldier_big_box_side":    ("Side Ammo Box",                "Боковой короб боеприпасов"),
    "chr_soldier_big_box_front":   ("Front Ammo Box",               "Фронтальный короб боеприпасов"),
    "badages_head_01":             ("Head Bandage",                 "Повязка на голову"),
    "chr_stripdancer_hat":         ("Stage Officer Cap",            "Сценическая фуражка"),
    "knife":                       ("Utility Knife",                "Нож"),
    "torch":                       ("Tactical Flashlight",          "Тактический фонарик"),
    "npc_hat_pattern_10_nosok1":   ("Knit Beanie",                  "Вязаная шапка"),
    "chr_heavy_nazzi_oxygen":      ("Heavy Oxygen Tank",            "Кислородный баллон"),
    "chr_heavy_nazzi_chest_bags":  ("Heavy Chest Pouches",          "Нагрудные подсумки"),
    "chr_heavy_nazzi_belt_bags":   ("Heavy Belt Pouches",           "Поясные подсумки"),
    "chr_soldier_nazzi_helm":      ("Reich Soldier Helmet",         "Каска солдата Рейха"),
    "chr_soldier_nazzi_side_bag":  ("Reich Side Pouch",             "Боковая сумка Рейха"),
    "chr_soldier_nazzi_balon_big": ("Large Back Tank",              "Большой заплечный баллон"),
    "chr_soldier_nazzi_attach_ammo1": ("Ammo Pouch Strip",          "Патронташ / подсумок"),
    "chr_scout_nazzi_balon":       ("Scout Oxygen Cylinder",        "Баллон разведчика"),
    "chr_scout_nazzi_body_bag":    ("Scout Body Pack",              "Сумка разведчика"),
    "chr_stalker_nazzi_att_u_f":   ("Front Chest Rig Plate",        "Нагрудная пластина разгрузки"),
    "chr_stalker_nazzi_att_u_b2":  ("Rear Armored Pack",            "Заспинный бронеблок"),
    "chr_sniper_nazzi_hat":        ("Reich Sniper Cap",             "Кепи снайпера Рейха"),
    "chr_sniper_nazzi_mask":       ("Reich Sniper Mask",            "Маска снайпера Рейха"),
    # Heavy Spartan / Common Heavy
    "chr_heavy_helm":              ("Heavy Assault Helmet",         "Штурмовой тяжёлый шлем"),
    "heavy_helmet":                ("Heavy Visor Helmet",           "Тяжёлый шлем с забралом"),
    "heavy_helmet_front_plate":    ("Helmet Visor Plate",           "Забрало тяжёлого шлема"),
    "helmet_lynx_01":              ("Lynx Tactical Helmet",         "Тактический шлем «Рысь»"),
    "shlem_gasmask_01":            ("Helmet + Gasmask Combo",       "Шлем с противогазом"),
    "shlem_gasmask_lighter_01":    ("Helmet + Gasmask (Light)",     "Шлем с противогазом (фонарь)"),
    "shlem_gasmask_01_no_face_guard": ("Helmet (Open Visor)",       "Шлем без щитка"),
    "chr_heavy_chest_plate":       ("Heavy Chest Plate",            "Нагрудная броня (тяж.)"),
    "chr_heavy_belly_armor":       ("Heavy Belly Plate",            "Защита живота"),
    "chr_heavy_shoulder_armor_l":  ("Left Shoulder Armor",          "Левый наплечник брони"),
    "chr_heavy_shoulder_armor_r":  ("Right Shoulder Armor",         "Правый наплечник брони"),
    "con_chr_heavy_shoulder_armor_l": ("Left Shoulder Armor",       "Левый наплечник брони"),
    "con_chr_heavy_shoulder_armor_r": ("Right Shoulder Armor",      "Правый наплечник брони"),
    "chr_heavy_side_armor_l":      ("Left Side Armor Plate",        "Левая боковая пластина"),
    "chr_heavy_side_armor_r":      ("Right Side Armor Plate",       "Правая боковая пластина"),
    "chr_heavy_leg_armor_l":       ("Left Leg Armor",               "Защита левой ноги"),
    "chr_heavy_leg_armor_r":       ("Right Leg Armor",              "Защита правой ноги"),
    "chr_heavy_wrist_armor_left":  ("Left Wrist Guard",             "Левый наруч"),
    "chr_heavy_wrist_armor_right": ("Right Wrist Guard",            "Правый наруч"),
    "chr_heavy_vorotnik_big_front":("Heavy Armored Collar",         "Бронированный воротник"),
    "chr_heavy_vorotnik_inner":    ("Inner Collar Guard",           "Внутренний воротник"),
    "heavy_front_armor_kevlavr":   ("Kevlar Front Vest",            "Кевларовый нагрудник"),
    "heavy_pelvis_armor_plate":    ("Pelvis Armor Plate",           "Бронещиток таза"),
    "heavy_left_calf_armor":       ("Leg Greave Armor",             "Бронещиток голени"),
    "drezina_bronya_shield":       ("Armored Ballistic Shield",     "Баллистический бронещит"),
    # Hats / Helmets / Masks
    "rus_helm1":                   ("Red Army Steel Helmet 1",      "Армейская каска (тип 1)"),
    "rus_helm2":                   ("Red Army Steel Helmet 2",      "Армейская каска (тип 2)"),
    "npc_hat_pattern_16_rus_helm1":("Red Army Steel Helmet",        "Армейская стальная каска"),
    "npc_hat_pattern_19_stroy_kaska_02": ("Hard Hat (Construction)","Строительная каска"),
    "stroy_kaska_01":              ("Construction Hard Hat 1",      "Строительная каска (тип 1)"),
    "stroy_kaska_04":              ("Construction Hard Hat 4",      "Строительная каска (тип 4)"),
    "stroy_kaska_06":              ("Construction Hard Hat 6",      "Строительная каска (тип 6)"),
    "nem_helm1":                   ("Stahlhelm Helmet",             "Стальная каска Рейха"),
    "nem_kape_officer1":           ("Reich Officer Cap 1",          "Офицерская фуражка Рейха 1"),
    "nem_kape_officer2":           ("Reich Officer Cap 2",          "Офицерская фуражка Рейха 2"),
    "rus_cape1":                   ("Red Line Officer Cap 1",       "Фуражка Красной Линии 1"),
    "rus_cape2":                   ("Red Line Officer Cap 2",       "Фуражка Красной Линии 2"),
    "ushanka1":                    ("Fur Hat (Ushanka)",            "Шапка-ушанка"),
    "nosok1":                      ("Knit Beanie 1",                "Вязаная шапка 1"),
    "nosok2":                      ("Knit Beanie 2",                "Вязаная шапка 2"),
    "nosok3":                      ("Knit Beanie 3",                "Вязаная шапка 3"),
    "nosok4":                      ("Knit Beanie 4",                "Вязаная шапка 4"),
    "att_hat_01":                  ("Field Hat 1",                  "Полевой головной убор 1"),
    "att_hat_02":                  ("Field Hat 2",                  "Полевой головной убор 2"),
    "att_hlem":                    ("Tactical Helmet",              "Боевой шлем"),
    "att_gasmask_01":              ("Gasmask (Type 1)",             "Противогаз (тип 1)"),
    "att_gasmask_02":              ("Gasmask (Type 2)",             "Противогаз (тип 2)"),
    "gas_mask_01":                 ("Gasmask (Standard)",           "Противогаз штатный"),
    "gas_mask_02":                 ("Gasmask (Heavy)",              "Противогаз усиленный"),
    "chr_scout_gasmask":           ("Scout Gasmask",                "Противогаз разведчика"),
    "chr_scout_nightvision":       ("Night Vision Goggles (NVG)",   "Прибор ночного видения (ПНВ)"),
    "att_night_vision_01":         ("Night Vision Goggles (NVG)",   "Прибор ночного видения (ПНВ)"),
    "xan_glasess":                 ("Tactical Goggles / Glasses",   "Тактические очки"),
    "glasses_02":                  ("Protective Goggles",           "Защитные очки"),
    "resperator_01":               ("Respirator Mask",              "Респиратор"),
    "npc_civilian_01_mask":        ("Cloth Face Mask",              "Тканевая маска"),
    "chr_female_npc_mask":         ("Face Mask",                    "Лицевая маска"),
    "chr_female_npc_cap":          ("Field Cap",                    "Полевая кепка"),
    "npc_civilian_01_cap":         ("Civilian Cap",                 "Кепка"),
    "npc_civilian_01_hat":         ("Civilian Hat",                 "Шапка"),
    "weld_helmet":                 ("Welding Helmet",               "Сварочная маска"),
    "stalker_helm":                ("Stalker Sealed Helmet",        "Гермошлем сталкера"),
    # Armor plates & Soldier / Sparta / Stalker gear
    "wpn_armor_01":                ("Chest Armor Plate",            "Нагрудная бронепластина"),
    "wpn_armor_03":                ("Body Armor Plate",             "Бронещиток корпуса"),
    "wpn_armor_04":                ("Limb Armor Plate",             "Бронещиток конечности"),
    "wpn_armor_06":                ("Forearm / Shin Plate",         "Щиток предплечья / голени"),
    "chr_soldier_wrist_armor":     ("Soldier Wrist Guard",          "Наруч солдата"),
    "chr_soldier_ataches_forearm": ("Forearm Armor Pad",            "Щиток предплечья"),
    "chr_soldier_ataches_helm":    ("Soldier Helmet",               "Шлем солдата"),
    "stalker_knee_pad":            ("Stalker Armor Pad",            "Защитный щиток сталкера"),
    "nakolenik_left":              ("Armor Pad (Left)",             "Защитный щиток (лев.)"),
    "nakolenik_right":             ("Armor Pad (Right)",            "Защитный щиток (прав.)"),
    "act_vorot":                   ("Armored Neck Guard",           "Броневоротник"),
    # Backpacks / Tanks / Radios
    "miller_backpack":             ("Spartan Tactical Backpack",    "Рюкзак Спарты"),
    "wpn_rukzak_01":               ("Field Backpack 1",             "Полевой рюкзак 1"),
    "wpn_rukzak_02":               ("Field Backpack 2",             "Полевой рюкзак 2"),
    "rukzak_01":                   ("Travel Rucksack",              "Походный рюкзак"),
    "chr_soldier_rucksack":        ("Soldier Rucksack",             "Вещмешок солдата"),
    "chr_soldier_ataches_rucksack":("Soldier Rucksack",             "Вещмешок солдата"),
    "stalker_big_balon":           ("Large Air Tank",               "Большой баллон сталкера"),
    "stalker_middle_balon":        ("Medium Air Tank",              "Средний баллон сталкера"),
    "att_ballon_01":               ("Air Cylinder",                 "Воздушный баллон"),
    "chr_miller_sparta_att_radio": ("Tactical Radio Pack",          "Тактическая рация"),
    "radio":                       ("Field Radio",                  "Полевая рация"),
    # Pouches / Bags / Accessories
    "wpn_podsumok_01":             ("Ammo Pouch 1",                 "Подсумок (тип 1)"),
    "wpn_podsumok_02":             ("Ammo Pouch 2",                 "Подсумок (тип 2)"),
    "wpn_podsumok_03":             ("Ammo Pouch 3",                 "Подсумок (тип 3)"),
    "wpn_podsumok_04":             ("Ammo Pouch 4",                 "Подсумок (тип 4)"),
    "wpn_podsumok_05":             ("Ammo Pouch 5",                 "Подсумок (тип 5)"),
    "podsumok_4":                  ("Utility Pouch",                "Поясной подсумок"),
    "wpn_ammo_01":                 ("Ammo Bandolier 1",             "Патронташ 1"),
    "wpn_ammo_02":                 ("Ammo Bandolier 2",             "Патронташ 2"),
    "wpn_ammo_03":                 ("Ammo Bandolier 3",             "Патронташ 3"),
    "wpn_ammo_05":                 ("Ammo Pouches",                 "Подсумок с патронами"),
    "wpn_ammo_06":                 ("Ammo Carrier",                 "Боекомплект"),
    "ammo_revolver_belt_01":       ("Revolver Ammo Belt",           "Патронташ револьвера"),
    "chr_soldier_ataches_bullet":  ("Chest Bullet Strip",           "Нагрудный патронташ"),
    "chr_miller_sparta_att_bag_1": ("Sparta Tactical Pouch 1",      "Подсумок Спарты 1"),
    "chr_miller_sparta_att_bag_3": ("Sparta Tactical Pouch 3",      "Подсумок Спарты 3"),
    "chr_miller_sparta_att_bag_4": ("Sparta Tactical Pouch 4",      "Подсумок Спарты 4"),
    "chr_miller_sparta_att_bag_7": ("Sparta Tactical Pouch 7",      "Подсумок Спарты 7"),
    "chr_miller_sparta_att_l_th":  ("Thigh Armor Rig",              "Набедренная пластина Спарты"),
    "chr_miller_sparta_att_r_sh":  ("Shoulder Armor Plate",         "Наплечник Спарты"),
    "miller_poket_small":          ("Small Utility Pocket",         "Малый подсумок"),
    "miller_poket_middle":         ("Medium Utility Pocket",        "Средний подсумок"),
    "miller_poket_large2":         ("Large Utility Pouch",          "Большой подсумок"),
    "miller_poket_xlarge":         ("XL Cargo Pouch",               "Крупный подсумок"),
    "heavy_poket_small":           ("Heavy Small Pouch",            "Малый карман брони"),
    "heavy_poket_middle":          ("Heavy Medium Pouch",           "Средний карман брони"),
    "heavy_poket_large":           ("Heavy Large Pouch",            "Большой карман брони"),
    "chr_heavy_bags_small":        ("Heavy Small Bag",              "Малая сумка брони"),
    "chr_heavy_bag_med":           ("Heavy Medium Bag",             "Средняя сумка брони"),
    "chr_heavy_bag_large":         ("Heavy Large Bag",              "Большая сумка брони"),
    "chr_soldier_ataches_bag_01":  ("Soldier Thigh Bag",            "Набедренная сумка"),
    "chr_soldier_ataches_bag_02":  ("Soldier Waist Pouch",          "Поясной подсумок"),
    "chr_soldier_ataches_bag_05":  ("Soldier Front Bag",            "Фронтальный подсумок"),
    "chr_soldier_gasmask_filter":  ("Spare Gasmask Filter",         "Запасной фильтр противогаза"),
    "chr_sniper_bag_small":        ("Sniper Arm Pouch",             "Нарукавный подсумок"),
    "pavel_outdoor_small_bag":     ("Field Small Bag",              "Полевая малая сумка"),
    "pavel_outdoor_big_bag":       ("Field Large Bag",              "Полевая большая сумка"),
    "pavel_outdoor_pouch":         ("Field Belt Pouch",             "Полевой поясной подсумок"),
    "pavel_outdoor_pouch2":        ("Field Utility Pouch",          "Полевой подсумок 2"),
    "pavel_outdoor_knife":         ("Combat Knife Sheath",          "Боевой нож в ножнах"),
    "pavel_outdoor_shovel":        ("Entrenching Shovel",           "Сапёрная лопатка"),
    "stalker_grenade_holder":      ("Grenade Holder Belt",          "Крепление для гранат"),
    "att_map_planshet":            ("Officer Map Case",             "Полевой планшет"),
    "wpn_cobura_01":               ("Pistol Holster",               "Кобура пистолета"),
    "wpn_flask_01":                ("Canteen Flask 1",              "Фляга 1"),
    "wpn_flask_02":                ("Canteen Flask 2",              "Фляга 2"),
    "wpn_knive_01":                ("Tactical Knife",               "Боевой нож"),
    "wpn_knives_01":               ("Throwing Knives Pouch",        "Метательные ножи"),
    "miller_machete":              ("Combat Machete",               "Мачете"),
    "wpn_medkit_01":               ("Field Medkit",                 "Аптечка"),
    "wpn_medkit_02":               ("Medical Pouch",                "Медподсумок"),
    "wpn_quiver_01":               ("Arrow Quiver",                 "Колчан для стрел"),
    "att_colchan_han":             ("Khan's Arrow Quiver",          "Колчан Хана"),
    "wpn_arrow":                   ("Quiver Arrows",                "Стрелы"),
    "poviazka_med":                ("Medic Armband",                "Повязка медика"),
    "chr_scout_whip":              ("Scout Rope / Strap",           "Снаряжение разведчика"),
    "rope_02":                     ("Climbing Rope",                "Альпинистская верёвка"),
    # Mutant armor modules
    "arahind_helmet":              ("Spider Armored Crest",         "Головной щиток паука"),
    "arahind_armor":               ("Spider Thorax Carapace",       "Грудной панцирь паука"),
    "arahind_plate_body":          ("Spider Dorsal Shell",          "Спинной панцирь паука"),
    "arahind_plate_tail":          ("Spider Abdomen Armor",         "Брюшной панцирь паука"),
    "arahind_plate_left":          ("Spider Left Leg Plate",        "Щиток левой лапы паука"),
    "arahind_plate_right":         ("Spider Right Leg Plate",       "Щиток правой лапы паука"),
    "arahnid_big_tail":            ("Spider Heavy Tail",            "Массивный хвост паука"),
    "big_mother_shoulderpad":      ("Left Armored Shoulder Carapace","Левый панцирный наплечник"),
    "big_mother_shoulderpad_right":("Right Armored Shoulder Carapace","Правый панцирный наплечник"),
    "aqua_male_sh":                ("Dorsal Shell Plate 0",         "Спинной щиток 0"),
    "aqua_male_sh_1":              ("Dorsal Shell Plate 1",         "Спинной щиток 1"),
    "aqua_male_sh_2":              ("Dorsal Shell Plate 2",         "Спинной щиток 2"),
    "aqua_male_sh_3":              ("Dorsal Shell Plate 3",         "Спинной щиток 3"),
    "fins":                        ("Swamp Dorsal Fin",             "Болотный плавник"),
    "trapochki":                   ("Swamp Kelp / Rags 1",          "Тина / лохмотья 1"),
    "trapochki2":                  ("Swamp Kelp / Rags 2",          "Тина / лохмотья 2"),
    "trapochki3":                  ("Swamp Kelp / Rags 3",          "Тина / лохмотья 3"),
}

BONE_SLOT_LABELS = {
    "bip01_head":          ("Head",      "голова"),
    "bip01_neck":          ("Neck",      "шея"),
    "bip01_spine":         ("Waist",     "пояс"),
    "bip01_spine1":        ("Torso",     "торс"),
    "bip01_spine2":        ("Back/Chest","спина/грудь"),
    "bip01_spine3":        ("Upper Chest","верх груди"),
    "bip01_pelvis":        ("Belt",      "пояс"),
    "bip01_l_clavicle":    ("L Collar",  "лев. ключица"),
    "bip01_r_clavicle":    ("R Collar",  "прав. ключица"),
    "bip01_l_upperarm":    ("L Shoulder","лев. плечо"),
    "bip01_r_upperarm":    ("R Shoulder","прав. плечо"),
    "bip01_luparmtwist":   ("L Shoulder","лев. плечо"),
    "bip01_ruparmtwist":   ("R Shoulder","прав. плечо"),
    "bip01_l_forearm":     ("L Forearm", "лев. предплечье"),
    "bip01_r_forearm":     ("R Forearm", "прав. предплечье"),
    "bip01_l_foretwist":   ("L Forearm", "лев. предплечье"),
    "bip01_r_foretwist":   ("R Forearm", "прав. предплечье"),
    "bip01_l_thigh":       ("L Thigh",   "лев. бедро"),
    "bip01_r_thigh":       ("R Thigh",   "прав. бедро"),
    "bip01_lthightwist":   ("L Thigh",   "лев. бедро"),
    "bip01_rthightwist":   ("R Thigh",   "прав. бедро"),
    "bip01_l_calf":        ("L Shin",    "лев. голень"),
    "bip01_r_calf":        ("R Shin",    "прав. голень"),
    "loc_attach_head":     ("Head",      "голова"),
    "loc_head":            ("Head",      "голова"),
    "loc_attach_front_left": ("Front L", "спереди слева"),
    "loc_attach_front_right":("Front R", "спереди справа"),
    "loc_attach_back_left":  ("Back L",  "сзади слева"),
    "loc_attach_back_right": ("Back R",  "сзади справа"),
    "loc_attach_left":     ("Left",      "слева"),
    "loc_attach_right":    ("Right",     "справа"),
    "attach__helmet":      ("Center",    "центр"),
    "attach__helmet_lft":  ("Left",      "слева"),
    "attach__helmet_rgt":  ("Right",     "справа"),
    "catriglleg3skin":     ("L Leg 1",   "лев. лапа 1"),
    "catrigrleg3skin":     ("R Leg 1",   "прав. лапа 1"),
    "catriglleg3003skin":  ("L Leg 2",   "лев. лапа 2"),
    "catrigrleg3009skin":  ("R Leg 2",   "прав. лапа 2"),
    "shel_attach_0":       ("Shell 0",   "щиток 0"),
    "shel_attach_1":       ("Shell 1",   "щиток 1"),
    "shel_attach_2":       ("Shell 2",   "щиток 2"),
    "shel_attach_3":       ("Shell 3",   "щиток 3"),
    "head_attach":         ("Head",      "голова"),
    "catrigllegankleskin": ("L Leg",     "лев. лапа"),
    "catrigrlegankleskin": ("R Leg",     "прав. лапа"),
}


def humanize_filename(stem: str) -> tuple[str, str]:
    if stem in NAME_MAP:
        return NAME_MAP[stem]
    # Clean automatic fallback
    clean = re.sub(r"^(chr_|npc_|wpn_|att_|con_)", "", stem)
    clean = clean.replace("_", " ").strip().title()
    return (clean, clean)


def make_display_names(child_rel: str, bone: str, need_slot_suffix: bool) -> tuple[str, str]:
    stem = child_rel.split("\\")[-1].lower()
    en, ru = humanize_filename(stem)
    if need_slot_suffix:
        bl = bone.lower()
        if bl in BONE_SLOT_LABELS:
            sen, sru = BONE_SLOT_LABELS[bl]
            en = f"{en} ({sen})"
            ru = f"{ru} ({sru})"
        else:
            en = f"{en} ({bone})"
            ru = f"{ru} ({bone})"
    return en, ru


def c_escape(s: str) -> str:
    return s.replace("\\", "\\\\").replace('"', '\\"')


def main() -> None:
    if not SDK_ROOT.exists():
        raise SystemExit(f"ReduxSDK content directory not found: {SDK_ROOT}")

    namespaces = []
    # 1. Official campaign & MP levels (highest trust!)
    for sub in ["maps/2033", "maps/2034", "maps/33_34", "maps/mp"]:
        p = SDK_ROOT / sub
        if not p.exists():
            continue
        for lvl_dir in sorted(p.iterdir()):
            if not lvl_dir.is_dir():
                continue
            luas = [f for f in lvl_dir.glob("gp_*.lua") if f.stat().st_size > 100]
            if luas:
                namespaces.append((f"{sub}/{lvl_dir.name}", luas, False))

    # 2. Clean official reusable entity groups (exclude groups/temp/* joke/wip files!)
    for sub in [
        "groups/monsters",
        "groups/Entity_props",
        "groups/npc_universal",
        "groups/Scenario_npc",
        "groups/mp",
        "groups/melnik_danila",
        "groups/dlc_story_khan",
        "groups/l15_2033",
        "groups/levels",
    ]:
        p = SDK_ROOT / sub
        if not p.exists():
            continue
        for gf in sorted(p.rglob("*.lua")):
            low_name = gf.name.lower()
            if "nosach_specnaz" in low_name or "hunny_bunny" in low_name:
                continue
            if gf.stat().st_size > 500:
                namespaces.append((f"groups/{gf.relative_to(SDK_ROOT / 'groups')}", [gf], True))

    print(f"Scanning {len(namespaces)} official SDK namespaces...")

    # raw[parent_base][(child_base, bone_lower)] -> list of (orig_bone, offset12, weight)
    human_raw = defaultdict(lambda: defaultdict(list))
    monster_raw = defaultdict(lambda: defaultdict(list))

    for ns_name, lua_list, is_grp in namespaces:
        by_id = {}
        by_guid = {}
        for lf in lua_list:
            try:
                txt = lf.read_text(encoding="utf-8", errors="ignore")
            except Exception:
                continue
            if "visual =" not in txt:
                continue
            ei, eg = parse_lua_entities(txt, is_grp)
            by_id.update(ei)
            by_guid.update(eg)

        # Weight campaign map levels 3x higher than group templates when choosing canonical offsets
        weight = 1 if is_grp else 3
        for e in by_id.values():
            parent = None
            if e["parent_guid"] and e["parent_guid"] in by_guid:
                parent = by_guid[e["parent_guid"]]
            elif e["parent_id"] != 65535 and e["parent_id"] in by_id:
                parent = by_id[e["parent_id"]]
            if not parent:
                continue
            pvis = strip_preset(parent["visual"])
            cvis = strip_preset(e["visual"])
            bone = e["att_bone"]
            if not pvis or not cvis or not bone:
                continue
            off = e["att_offset"]
            if off is None:
                off = [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0]

            if pvis.startswith("dynamic\\human\\"):
                if "\\human_models_test\\" in pvis or "\\test_new_actor\\" in pvis:
                    continue
                if is_valid_human_wearable(cvis, bone, e["class"]):
                    human_raw[pvis][(cvis, bone.lower())].append((bone, off, weight))
            elif pvis.startswith("dynamic\\monsters\\"):
                if is_valid_monster_module(pvis, cvis, bone):
                    monster_raw[pvis][(cvis, bone.lower())].append((bone, off, weight))

    def build_model_entries(raw_dict, is_monster: bool):
        final_models = []
        for pvis in sorted(raw_dict.keys()):
            slots = raw_dict[pvis]
            # Score every (child, bone) slot by weighted occurrence count
            scored = []
            for (cvis, bone_low), obs in slots.items():
                total_w = sum(x[2] for x in obs)
                raw_cnt = len(obs)
                # Pick dominant rounded offset
                buckets = Counter()
                bucket_val = {}
                for orig_b, off, w in obs:
                    bk = tuple(round(v, 3) for v in off)
                    buckets[bk] += w
                    if bk not in bucket_val:
                        bucket_val[bk] = (orig_b, off)
                best_bk, _ = buckets.most_common(1)[0]
                best_bone, best_off = bucket_val[best_bk]
                if is_monster:
                    cat, excl = (CAT_MUTANT, False)
                else:
                    cat, excl = classify_human_category(cvis, best_bone)
                scored.append({
                    "child": cvis,
                    "bone": best_bone,
                    "bone_low": bone_low,
                    "offset": best_off,
                    "score": total_w,
                    "count": raw_cnt,
                    "cat": cat,
                    "excl": excl,
                })

            # Sort by category priority, then descending occurrence score
            cat_order = {
                CAT_MUTANT: 0,
                CAT_HEADGEAR: 1,
                CAT_FACEMASK: 2,
                CAT_ARMOR: 3,
                CAT_BACKGEAR: 4,
                CAT_POUCHES: 5,
            }
            # Cap extremely prolific humans (e.g. melnik / chr_soldier used in 50 cutscenes) to top 24 most canonical modules
            scored.sort(key=lambda x: (-x["score"], cat_order.get(x["cat"], 9), x["child"], x["bone_low"]))
            if not is_monster and len(scored) > 24:
                # Keep top per category so helmets/masks/armor/backgear are never crowded out by pouches
                kept = []
                limits = {CAT_HEADGEAR: 5, CAT_FACEMASK: 5, CAT_ARMOR: 8, CAT_BACKGEAR: 4, CAT_POUCHES: 6}
                cat_used = Counter()
                for item in scored:
                    if cat_used[item["cat"]] < limits.get(item["cat"], 5) and len(kept) < 24:
                        kept.append(item)
                        cat_used[item["cat"]] += 1
                scored = kept

            # Promote filtered gasmask (att_gasmask_01.model) as canonical default whenever SDK assigned
            # the filter-less att_gasmask_01_mustdie.model (identical maskbone origin & head straps),
            # keeping the original no-filter variant right next to it as an optional unchecked choice.
            if not is_monster:
                by_key = {(x["child"], x["bone_low"]): x for x in scored}
                injected = []
                for item in list(scored):
                    if item["child"].endswith("\\att_gasmask_01_mustdie"):
                        full_child = item["child"][:-len("_mustdie")]
                        full_key = (full_child, item["bone_low"])
                        if full_key in by_key:
                            if by_key[full_key]["score"] <= item["score"]:
                                by_key[full_key]["score"] = item["score"] + 1
                        else:
                            cloned = dict(item)
                            cloned["child"] = full_child
                            cloned["score"] = item["score"] + 1
                            injected.append(cloned)
                            by_key[full_key] = cloned
                scored.extend(injected)

            # Final presentation sort by category then score
            scored.sort(key=lambda x: (cat_order.get(x["cat"], 9), -x["score"], x["child"], x["bone_low"]))

            # Decide which items need bone-slot suffix (when same child model appears on >1 bone, or limb armor)
            child_freq = Counter(x["child"] for x in scored)
            # Decide canonical default kit (non-overlapping):
            # - Mutants: core plates/carapace ON by default (skip fins/trapochki clutter on aqua_male unless toggled!)
            # - Humans: defaultOn marks the canonical "Комплект (Авто)" loadout (1 headgear, 1 mask, 1 backgear, non-overlapping bone armor, top 2 pouches)
            used_excl_cats = set()
            used_armor_bones = set()
            used_pouch_bones = set()
            pouch_defaults = 0

            model_mods = []
            used_ids = set()
            for idx, item in enumerate(scored):
                need_suf = (child_freq[item["child"]] > 1) or (
                    item["cat"] in (CAT_ARMOR, CAT_MUTANT) and item["bone_low"] in BONE_SLOT_LABELS
                )
                en, ru = make_display_names(item["child"], item["bone"], need_suf)

                if is_monster:
                    stem = item["child"].split("\\")[-1].lower()
                    is_def = not ("fins" in stem or "trapochki" in stem)
                else:
                    is_def = False
                    c = item["cat"]
                    if item["excl"]:
                        if c not in used_excl_cats:
                            used_excl_cats.add(c)
                            is_def = True
                    elif c == CAT_ARMOR:
                        if item["bone_low"] not in used_armor_bones:
                            used_armor_bones.add(item["bone_low"])
                            is_def = True
                    elif c == CAT_BACKGEAR:
                        if c not in used_excl_cats:
                            used_excl_cats.add(c)
                            is_def = True
                    elif c == CAT_POUCHES:
                        if pouch_defaults < 3 and item["bone_low"] not in used_pouch_bones:
                            used_pouch_bones.add(item["bone_low"])
                            pouch_defaults += 1
                            is_def = True

                # Stable deterministic option ID
                base_stem = re.sub(r"[^a-z0-9_]", "_", item["child"].split("\\")[-1].lower())
                bone_tag = re.sub(r"[^a-z0-9_]", "_", item["bone_low"])
                prefix = "mut_" if is_monster else "hum_"
                opt_id = f"{prefix}{base_stem}"
                if opt_id in used_ids or child_freq[item["child"]] > 1:
                    opt_id = f"{prefix}{base_stem}_{bone_tag}"
                if opt_id in used_ids:
                    opt_id = f"{opt_id}_{idx}"
                used_ids.add(opt_id)

                model_mods.append({
                    "id": opt_id,
                    "cat": item["cat"],
                    "excl": item["excl"],
                    "def": is_def,
                    "en": en,
                    "ru": ru,
                    "bone": item["bone"],
                    "vfs": "content\\meshes\\" + item["child"] + ".model",
                    "off": item["offset"],
                })

            if model_mods:
                final_models.append((pvis, is_monster, model_mods))
        return final_models

    human_models = build_model_entries(human_raw, is_monster=False)
    monster_models = build_model_entries(monster_raw, is_monster=True)
    all_models = human_models + monster_models

    # Build string-pooled / compact C++ .inl file
    all_mods_flat = []
    model_spans = []
    for pvis, is_mon, mods in all_models:
        start = len(all_mods_flat)
        all_mods_flat.extend(mods)
        model_spans.append((pvis, pvis.split("\\")[-1], is_mon, start, len(mods)))

    lines = [
        "// Auto-generated by scripts/extract_sdk_character_modules.py from ReduxSDK (read-only metadata).",
        "// Contains ONLY model path strings, bone/locator names, localized UI labels, and 4A att_offset transforms.",
        "// Zero copyrighted meshes or textures are included; every module is dynamically filtered against the user's opened VFS.",
        f"// Human base models: {len(human_models)} | Armored monster base models: {len(monster_models)} | Total module rows: {len(all_mods_flat)}",
        "",
        "struct SdkCharacterModuleRow {",
        "    const char* id;",
        "    WeaponAttachCategory category;",
        "    bool exclusiveInCategory;",
        "    bool canonicalDefault;",
        "    const char* nameEn;",
        "    const char* nameRu;",
        "    const char* anchorName;",
        "    const char* vfsModelPath;",
        "    float offset[12];",
        "};",
        "",
        "struct SdkCharacterModelSpan {",
        "    const char* relModelKey;   // e.g. \"dynamic\\\\human\\\\mp_characters\\\\heavy_nazzi\\\\chr_heavy_nazzi\"",
        "    const char* baseName;      // e.g. \"chr_heavy_nazzi\"",
        "    bool isMonster;",
        "    uint32_t startIdx;",
        "    uint32_t count;",
        "};",
        "",
        "static const SdkCharacterModuleRow kSdkCharacterModules[] = {",
    ]

    for m in all_mods_flat:
        off_str = ", ".join(f"{v:.5f}f" for v in m["off"])
        lines.append(
            f'    {{ "{c_escape(m["id"])}", WeaponAttachCategory::{m["cat"]}, '
            f'{"true" if m["excl"] else "false"}, {"true" if m["def"] else "false"}, '
            f'"{c_escape(m["en"])}", "{c_escape(m["ru"])}", '
            f'"{c_escape(m["bone"])}", "{c_escape(m["vfs"])}", {{ {off_str} }} }},'
        )

    lines.append("};")
    lines.append("")
    lines.append("static const SdkCharacterModelSpan kSdkCharacterModelSpans[] = {")
    for pvis, bname, is_mon, start, cnt in model_spans:
        lines.append(
            f'    {{ "{c_escape(pvis)}", "{c_escape(bname)}", {"true" if is_mon else "false"}, {start}u, {cnt}u }},'
        )
    lines.append("};")
    lines.append("")

    OUT_INL.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {OUT_INL} ({OUT_INL.stat().st_size:,} bytes): "
          f"{len(human_models)} humans, {len(monster_models)} monsters, {len(all_mods_flat)} total rows.")


if __name__ == "__main__":
    main()
