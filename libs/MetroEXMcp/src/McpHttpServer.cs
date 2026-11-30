using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Text;
using System.Threading;

namespace MetroEXMcp {
    public class McpHttpServer : IDisposable {
        private readonly McpProtocol _protocol;
        private readonly ConcurrentDictionary<string, DateTime> _sessions = new ConcurrentDictionary<string, DateTime>();
        private HttpListener _listener;
        private Thread _listenThread;
        private volatile bool _running;

        public int Port { get; private set; }
        public bool IsRunning => _running;
        public string EndpointUrl => $"http://127.0.0.1:{Port}/mcp";

        public McpHttpServer(IMcpBackend backend) {
            _protocol = new McpProtocol(backend);
        }

        public bool Start(int port, out string errorMessage) {
            errorMessage = null;
            if (_running) {
                return true;
            }

            try {
                _listener = new HttpListener();
                _listener.Prefixes.Add($"http://127.0.0.1:{port}/");
                _listener.Start();
                Port = port;
                _running = true;

                _listenThread = new Thread(ListenLoop) {
                    IsBackground = true,
                    Name = "MetroEX-MCP-HTTP"
                };
                _listenThread.Start();
                return true;
            } catch (Exception ex) {
                errorMessage = ex.Message;
                try { _listener?.Close(); } catch { }
                _listener = null;
                _running = false;
                return false;
            }
        }

        public void Stop() {
            _running = false;
            var listener = _listener;
            _listener = null;
            if (listener != null) {
                try { listener.Abort(); } catch { }
                try { listener.Close(); } catch { }
            }
            var thread = _listenThread;
            _listenThread = null;
            if (thread != null && thread.IsAlive) {
                thread.Join(150);
            }
        }

        public void Dispose() {
            Stop();
        }

        private void ListenLoop() {
            while (_running && _listener != null) {
                HttpListenerContext ctx;
                try {
                    ctx = _listener.GetContext();
                } catch (HttpListenerException) {
                    break;
                } catch (ObjectDisposedException) {
                    break;
                } catch {
                    if (!_running) break;
                    continue;
                }

                ThreadPool.QueueUserWorkItem(_ => HandleContext(ctx));
            }
        }

        private void HandleContext(HttpListenerContext ctx) {
            var req = ctx.Request;
            var resp = ctx.Response;
            try {
                // Security: strict loopback only
                if (!req.IsLocal) {
                    WriteJson(resp, 403, "{\"error\":\"Localhost only\"}");
                    return;
                }

                string path = (req.Url.AbsolutePath ?? "/").TrimEnd('/');
                if (path == "/health") {
                    WriteJson(resp, 200, McpJson.Serialize(new Dictionary<string, object> {
                        ["status"] = "ok",
                        ["protocol"] = McpProtocol.ProtocolVersion,
                        ["endpoint"] = EndpointUrl
                    }));
                    return;
                }

                if (path != "/mcp") {
                    WriteJson(resp, 404, "{\"error\":\"Not found. Use /mcp\"}");
                    return;
                }

                if (req.HttpMethod == "DELETE") {
                    string sid = req.Headers["Mcp-Session-Id"];
                    if (!string.IsNullOrEmpty(sid)) {
                        _sessions.TryRemove(sid, out _);
                    }
                    resp.StatusCode = 200;
                    resp.Close();
                    return;
                }

                if (req.HttpMethod == "GET") {
                    resp.StatusCode = 405;
                    resp.AddHeader("Allow", "POST, DELETE");
                    resp.Close();
                    return;
                }

                if (req.HttpMethod != "POST") {
                    resp.StatusCode = 405;
                    resp.AddHeader("Allow", "POST, DELETE");
                    resp.Close();
                    return;
                }

                string body;
                using (var reader = new StreamReader(req.InputStream, Encoding.UTF8)) {
                    body = reader.ReadToEnd();
                }

                string sessionId = req.Headers["Mcp-Session-Id"];
                string responseJson = _protocol.HandleMessage(body, out bool isInit);

                if (isInit) {
                    sessionId = Guid.NewGuid().ToString("N");
                    _sessions[sessionId] = DateTime.UtcNow;
                }

                if (!string.IsNullOrEmpty(sessionId)) {
                    resp.AddHeader("Mcp-Session-Id", sessionId);
                }

                if (responseJson == null) {
                    // JSON-RPC notification -> 202 Accepted
                    resp.StatusCode = 202;
                    resp.Close();
                    return;
                }

                WriteJson(resp, 200, responseJson);
            } catch (Exception ex) {
                try {
                    WriteJson(resp, 500, McpJson.Serialize(new Dictionary<string, object> {
                        ["jsonrpc"] = "2.0",
                        ["id"] = null,
                        ["error"] = new Dictionary<string, object> {
                            ["code"] = -32603,
                            ["message"] = ex.Message
                        }
                    }));
                } catch { }
            }
        }

        private static void WriteJson(HttpListenerResponse resp, int statusCode, string json) {
            byte[] bytes = Encoding.UTF8.GetBytes(json);
            resp.StatusCode = statusCode;
            resp.ContentType = "application/json; charset=utf-8";
            resp.ContentEncoding = Encoding.UTF8;
            resp.ContentLength64 = bytes.Length;
            resp.OutputStream.Write(bytes, 0, bytes.Length);
            resp.OutputStream.Close();
        }
    }
}
