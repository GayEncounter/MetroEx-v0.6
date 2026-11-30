using System;
using System.Collections.Generic;

namespace MetroEXMcp {
    public class McpToolContent {
        public string Type { get; set; }
        public string Text { get; set; }
        public string Data { get; set; }
        public string MimeType { get; set; }
    }

    public class McpToolResult {
        public bool IsError { get; set; }
        public List<McpToolContent> Content { get; set; } = new List<McpToolContent>();

        public static McpToolResult OkText(string text) {
            return new McpToolResult {
                IsError = false,
                Content = new List<McpToolContent> {
                    new McpToolContent { Type = "text", Text = text ?? string.Empty }
                }
            };
        }

        public static McpToolResult OkImage(byte[] pngBytes, string metadataJson = null) {
            var res = new McpToolResult { IsError = false };
            if (!string.IsNullOrEmpty(metadataJson)) {
                res.Content.Add(new McpToolContent { Type = "text", Text = metadataJson });
            }
            if (pngBytes != null && pngBytes.Length > 0) {
                res.Content.Add(new McpToolContent {
                    Type = "image",
                    MimeType = "image/png",
                    Data = Convert.ToBase64String(pngBytes)
                });
            }
            return res;
        }

        public static McpToolResult Error(string message) {
            return new McpToolResult {
                IsError = true,
                Content = new List<McpToolContent> {
                    new McpToolContent { Type = "text", Text = message ?? "Unknown error" }
                }
            };
        }
    }

    public class McpResourceResult {
        public string Uri { get; set; }
        public string MimeType { get; set; }
        public string Text { get; set; }
    }

    public interface IMcpBackend {
        McpToolResult CallTool(string toolName, Dictionary<string, object> arguments);
        McpResourceResult ReadResource(string uri);
        void OnMcpActivity(string method, string summary, bool isError);
    }
}
