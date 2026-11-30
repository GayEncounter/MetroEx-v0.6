using System;
using System.Collections.Generic;
using System.Web.Script.Serialization;

namespace MetroEXMcp {
    public static class McpJson {
        private static JavaScriptSerializer CreateSerializer() {
            return new JavaScriptSerializer {
                MaxJsonLength = 64 * 1024 * 1024,
                RecursionLimit = 64
            };
        }

        public static string Serialize(object obj) {
            return CreateSerializer().Serialize(obj);
        }

        public static Dictionary<string, object> DeserializeObject(string json) {
            return CreateSerializer().Deserialize<Dictionary<string, object>>(json);
        }

        public static string GetString(Dictionary<string, object> args, string key, string defaultValue = "") {
            if (args != null && args.TryGetValue(key, out object val) && val != null) {
                return Convert.ToString(val);
            }
            return defaultValue;
        }

        public static bool HasKey(Dictionary<string, object> args, string key) {
            return args != null && args.ContainsKey(key) && args[key] != null;
        }

        public static bool GetBool(Dictionary<string, object> args, string key, bool defaultValue = false) {
            if (args != null && args.TryGetValue(key, out object val) && val != null) {
                if (val is bool b) return b;
                if (bool.TryParse(Convert.ToString(val), out bool parsed)) return parsed;
            }
            return defaultValue;
        }

        public static long GetInt64(Dictionary<string, object> args, string key, long defaultValue = 0) {
            if (args != null && args.TryGetValue(key, out object val) && val != null) {
                try { return Convert.ToInt64(val); } catch { }
            }
            return defaultValue;
        }

        public static double GetDouble(Dictionary<string, object> args, string key, double defaultValue = 0.0) {
            if (args != null && args.TryGetValue(key, out object val) && val != null) {
                try { return Convert.ToDouble(val, System.Globalization.CultureInfo.InvariantCulture); } catch { }
            }
            return defaultValue;
        }

        public static long[] GetInt64Array(Dictionary<string, object> args, string key) {
            if (args == null || !args.TryGetValue(key, out object val) || val == null) {
                return Array.Empty<long>();
            }
            var list = new List<long>();
            if (val is System.Collections.IEnumerable enumerable && !(val is string)) {
                foreach (object item in enumerable) {
                    if (item == null) continue;
                    try { list.Add(Convert.ToInt64(item)); } catch { }
                }
            } else {
                string s = Convert.ToString(val);
                if (!string.IsNullOrWhiteSpace(s)) {
                    foreach (string tok in s.Split(new[] { ',', ';', ' ' }, StringSplitOptions.RemoveEmptyEntries)) {
                        if (long.TryParse(tok.Trim(), out long parsed)) list.Add(parsed);
                    }
                }
            }
            return list.ToArray();
        }

        public static string[] GetStringArray(Dictionary<string, object> args, string key) {
            if (args == null || !args.TryGetValue(key, out object val) || val == null) {
                return Array.Empty<string>();
            }
            var list = new List<string>();
            if (val is System.Collections.IEnumerable enumerable && !(val is string)) {
                foreach (object item in enumerable) {
                    if (item == null) continue;
                    string s = Convert.ToString(item);
                    if (!string.IsNullOrWhiteSpace(s)) list.Add(s);
                }
            } else {
                string s = Convert.ToString(val);
                if (!string.IsNullOrWhiteSpace(s)) {
                    foreach (string tok in s.Split(new[] { ',', ';' }, StringSplitOptions.RemoveEmptyEntries)) {
                        string tr = tok.Trim();
                        if (!string.IsNullOrEmpty(tr)) list.Add(tr);
                    }
                }
            }
            return list.ToArray();
        }
    }
}
