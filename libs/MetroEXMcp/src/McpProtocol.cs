using System;
using System.Collections.Generic;

namespace MetroEXMcp {
    public class McpProtocol {
        public const string ProtocolVersion = "2025-03-26";
        private readonly IMcpBackend _backend;

        public McpProtocol(IMcpBackend backend) {
            _backend = backend ?? throw new ArgumentNullException(nameof(backend));
        }

        /// <summary>
        /// Processes a single JSON-RPC 2.0 message string.
        /// Returns null for JSON-RPC notifications (no id).
        /// </summary>
        public string HandleMessage(string rawJson, out bool isInitialize) {
            isInitialize = false;
            Dictionary<string, object> req;
            try {
                req = McpJson.DeserializeObject(rawJson);
                if (req == null) {
                    return MakeError(null, -32700, "Parse error: empty JSON object");
                }
            } catch (Exception ex) {
                return MakeError(null, -32700, "Parse error: " + ex.Message);
            }

            object id = req.ContainsKey("id") ? req["id"] : null;
            bool isNotification = !req.ContainsKey("id");
            string method = McpJson.GetString(req, "method", "");
            var @params = (req.ContainsKey("params") && req["params"] is Dictionary<string, object> p)
                ? p
                : new Dictionary<string, object>();

            if (string.IsNullOrEmpty(method)) {
                return isNotification ? null : MakeError(id, -32600, "Invalid Request: missing method");
            }

            try {
                switch (method) {
                    case "initialize": {
                        isInitialize = true;
                        string clientVer = McpJson.GetString(@params, "protocolVersion", ProtocolVersion);
                        _backend.OnMcpActivity("initialize", "client protocol=" + clientVer, false);
                        var result = new Dictionary<string, object> {
                            ["protocolVersion"] = ProtocolVersion,
                            ["capabilities"] = new Dictionary<string, object> {
                                ["tools"] = new Dictionary<string, object> { ["listChanged"] = false },
                                ["resources"] = new Dictionary<string, object> { ["subscribe"] = false, ["listChanged"] = false }
                            },
                            ["serverInfo"] = new Dictionary<string, object> {
                                ["name"] = "MetroEX-MCP",
                                ["version"] = "1.0.0"
                            }
                        };
                        return MakeResult(id, result);
                    }

                    case "notifications/initialized":
                    case "notifications/cancelled":
                        return null;

                    case "ping":
                        return isNotification ? null : MakeResult(id, new Dictionary<string, object>());

                    case "tools/list": {
                        var result = new Dictionary<string, object> {
                            ["tools"] = McpToolCatalog.GetTools()
                        };
                        return MakeResult(id, result);
                    }

                    case "tools/call": {
                        string toolName = McpJson.GetString(@params, "name", "");
                        var toolArgs = (@params.ContainsKey("arguments") && @params["arguments"] is Dictionary<string, object> a)
                            ? a
                            : new Dictionary<string, object>();

                        if (string.IsNullOrEmpty(toolName)) {
                            return MakeError(id, -32602, "Missing tool name");
                        }

                        McpToolResult toolResult = _backend.CallTool(toolName, toolArgs);
                        _backend.OnMcpActivity("tools/call", toolName, toolResult.IsError);

                        var contentList = new List<Dictionary<string, object>>();
                        foreach (var c in toolResult.Content) {
                            var item = new Dictionary<string, object> { ["type"] = c.Type };
                            if (c.Type == "image") {
                                item["data"] = c.Data;
                                item["mimeType"] = c.MimeType ?? "image/png";
                            } else {
                                item["text"] = c.Text ?? string.Empty;
                            }
                            contentList.Add(item);
                        }

                        var result = new Dictionary<string, object> {
                            ["content"] = contentList,
                            ["isError"] = toolResult.IsError
                        };
                        return MakeResult(id, result);
                    }

                    case "resources/list": {
                        var result = new Dictionary<string, object> {
                            ["resources"] = McpToolCatalog.GetResources()
                        };
                        return MakeResult(id, result);
                    }

                    case "resources/read": {
                        string uri = McpJson.GetString(@params, "uri", "");
                        if (string.IsNullOrEmpty(uri)) {
                            return MakeError(id, -32602, "Missing resource uri");
                        }
                        McpResourceResult res = _backend.ReadResource(uri);
                        _backend.OnMcpActivity("resources/read", uri, res == null);
                        if (res == null) {
                            return MakeError(id, -32002, "Resource not found: " + uri);
                        }
                        var result = new Dictionary<string, object> {
                            ["contents"] = new List<Dictionary<string, object>> {
                                new Dictionary<string, object> {
                                    ["uri"] = res.Uri,
                                    ["mimeType"] = res.MimeType ?? "application/json",
                                    ["text"] = res.Text ?? string.Empty
                                }
                            }
                        };
                        return MakeResult(id, result);
                    }

                    default:
                        return isNotification ? null : MakeError(id, -32601, "Method not found: " + method);
                }
            } catch (Exception ex) {
                _backend.OnMcpActivity(method, ex.ToString(), true);
                return isNotification ? null : MakeError(id, -32603, "Internal error: " + ex.GetType().Name + ": " + ex.Message);
            }
        }

        private static string MakeResult(object id, object result) {
            return McpJson.Serialize(new Dictionary<string, object> {
                ["jsonrpc"] = "2.0",
                ["id"] = id,
                ["result"] = result
            });
        }

        private static string MakeError(object id, int code, string message) {
            return McpJson.Serialize(new Dictionary<string, object> {
                ["jsonrpc"] = "2.0",
                ["id"] = id,
                ["error"] = new Dictionary<string, object> {
                    ["code"] = code,
                    ["message"] = message
                }
            });
        }
    }
}
