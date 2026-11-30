using System;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace MetroEXControls {
    public static class DarkTitleBar {
        private const int DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1 = 19;
        private const int DWMWA_USE_IMMERSIVE_DARK_MODE = 20;

        [DllImport("dwmapi.dll", PreserveSig = true)]
        private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);

        [DllImport("uxtheme.dll", ExactSpelling = true, CharSet = CharSet.Unicode)]
        private static extern int SetWindowTheme(IntPtr hwnd, string pszSubAppName, string pszSubIdList);

        public static void ApplyToForm(Form form) {
            if (form == null) return;
            Action apply = () => {
                try {
                    if (!form.IsHandleCreated) return;
                    int dark = 1;
                    if (DwmSetWindowAttribute(form.Handle, DWMWA_USE_IMMERSIVE_DARK_MODE, ref dark, sizeof(int)) != 0) {
                        DwmSetWindowAttribute(form.Handle, DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1, ref dark, sizeof(int));
                    }
                } catch { }
            };

            if (form.IsHandleCreated) {
                apply();
            } else {
                form.HandleCreated += (s, e) => apply();
            }
        }

        public static void ApplyDarkExplorerTheme(Control control) {
            if (control == null) return;
            Action apply = () => {
                try {
                    if (control.IsHandleCreated) {
                        SetWindowTheme(control.Handle, "DarkMode_Explorer", null);
                    }
                } catch { }
            };

            if (control.IsHandleCreated) {
                apply();
            } else {
                control.HandleCreated += (s, e) => apply();
            }
        }
    }
}
