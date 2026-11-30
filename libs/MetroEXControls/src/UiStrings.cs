using System;

namespace MetroEXControls {
    /// <summary>
    /// Lightweight bilingual (EN / RU) UI localization registry shared by MetroEXControls and C++/CLI MainForm/Dialogs.
    /// </summary>
    public static class UiStrings {
        private static string sLanguage = "en";

        public static event Action LanguageChanged;

        public static string Language {
            get { return sLanguage; }
            set { SetLanguage(value); }
        }

        public static bool IsRussian {
            get { return string.Equals(sLanguage, "ru", StringComparison.OrdinalIgnoreCase); }
        }

        public static bool SetLanguage(string lang) {
            string norm = (!string.IsNullOrEmpty(lang) && lang.Trim().StartsWith("ru", StringComparison.OrdinalIgnoreCase))
                ? "ru"
                : "en";
            if (string.Equals(sLanguage, norm, StringComparison.Ordinal)) {
                return false;
            }
            sLanguage = norm;
            LanguageChanged?.Invoke();
            return true;
        }

        public static string T(string en, string ru) {
            return IsRussian ? ru : en;
        }

        public static string FaceDeltaTooltip() {
            return T(
                "+Delta — Facial Micro-Expressions & Eye Blinks (face_idle_delta)\n\n" +
                "Layers the skeleton's background additive animation 'face_idle_delta' on top of the Base Face pose and body motion — adding natural eye blinking and subtle facial motion.\n" +
                "• Available only on characters whose skeleton has a facial rig and 'face_idle_delta' (disabled on HUD hands/weapons).\n" +
                "• ON: character blinks and subtly animates facial expressions in real time, just like in-game.\n" +
                "• OFF: face stays static without background blinking.",

                "+Delta — микромимика и моргание лица (face_idle_delta)\n\n" +
                "Накладывает поверх лица персонажа фоновую аддитивную анимацию face_idle_delta — моргание глаз и живые микровыражения (поверх базовой позы Face Base и текущей анимации тела).\n" +
                "• Активна только у моделей с лицевым скелетом и клипом face_idle_delta (у рук и оружия кнопка неактивна).\n" +
                "• ВКЛ: персонаж периодически моргает и оживляет мимику в реальном времени, как в игре.\n" +
                "• ВЫКЛ: лицо остаётся статичным без фонового моргания."
            );
        }

        public static string MotionSubstTooltip() {
            return T(
                "Subst — Model Motion Substitutions (Chunk 34 motion_substs)\n\n" +
                "In Metro, all NPCs share generic animation names (e.g. 'face_idle_0'), while each character's .model Chunk 34 can redirect them to unique clips (e.g. 'face_idle_0' -> 'face_idle_khan'; also used for some body clips).\n" +
                "• ON (default): automatically plays the character's actual in-game redirected animation (a 'source -> target' banner appears below the filter).\n" +
                "• OFF: disables redirection and plays the raw shared clip under the exact selected name (useful for comparing raw vs character-specific motions).",

                "Subst — подмены анимаций модели (Chunk 34 motion_substs)\n\n" +
                "В Metro у всех NPC общий набор имён анимаций (например, face_idle_0), но внутри .model (Chunk 34) может быть прописан редирект: «вместо face_idle_0 играть уникальную face_idle_khan» (бывает и для телесных клипов).\n" +
                "• ВКЛ (по умолчанию): при выборе клипа автоматически проигрывается реальная игровая подмена персонажа (под фильтром показывается стрелка source -> target).\n" +
                "• ВЫКЛ: редирект отключается, проигрывается «сырой» исходный клип ровно под выбранным именем."
            );
        }

        public static string FaceBaseTooltip(string defaultFaceName) {
            if (!string.IsNullOrEmpty(defaultFaceName)) {
                return T(
                    "Face Base Pose (head partition): layers '" + defaultFaceName + "' underneath body motions so the face matches the character's in-game neutral pose instead of raw bind pose.",
                    "Базовая поза лица (head partition): подкладывает '" + defaultFaceName + "' под телесные анимации, чтобы лицо соответствовало нейтральной позе персонажа в игре, а не сырой bind-позе."
                );
            }
            return T(
                "Face Base Pose layer from model Chunk 34 motion_substs (head partition).",
                "Базовый слой позы лица из Chunk 34 motion_substs модели (раздел головы)."
            );
        }
    }
}
