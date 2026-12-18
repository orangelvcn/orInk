"""InkStudio MCP stdio server for Windows. Uses only the Python standard library."""
import argparse
import base64
import ctypes as c
from ctypes import wintypes as w
import json
import mmap
from pathlib import Path
import struct
import sys
import uuid

CAPACITY = 6 * 1024 * 1024
user = c.WinDLL("user32", use_last_error=True)
user.FindWindowExW.argtypes = (w.HWND, w.HWND, w.LPCWSTR, w.LPCWSTR)
user.FindWindowExW.restype = w.HWND
user.GetWindowThreadProcessId.argtypes = (w.HWND, c.POINTER(w.DWORD))
user.SendMessageTimeoutW.argtypes = (w.HWND, w.UINT, w.WPARAM, c.c_void_p, w.UINT, w.UINT, c.POINTER(c.c_size_t))
user.SendMessageTimeoutW.restype = w.LPARAM


class Packet(c.Structure):
    _fields_ = [("tag", c.c_size_t), ("size", w.DWORD), ("data", c.c_void_p)]


def window(pid):
    matches = []
    handle = None
    while True:
        handle = user.FindWindowExW(None, handle, "InkStudioMainWnd", None)
        if not handle:
            break
        current = w.DWORD()
        user.GetWindowThreadProcessId(handle, c.byref(current))
        if pid is None or pid == current.value:
            matches.append(handle)
    if not matches:
        raise ValueError("未找到正在运行的 InkStudio。")
    if len(matches) != 1:
        raise ValueError("有多个画板，请用 --pid 指定目标进程。")
    return matches[0]


def request(payload, pid):
    token = uuid.uuid4().hex
    raw = (token + "\n" + json.dumps(payload, ensure_ascii=False, allow_nan=False)).encode("utf-16-le")
    if len(raw) > 131072:
        raise ValueError("请求过长，请分批写入。")
    buf = c.create_string_buffer(raw)
    packet = Packet(0x494e4b42, len(raw), c.cast(buf, c.c_void_p))
    result = c.c_size_t()
    with mmap.mmap(-1, CAPACITY, tagname="Local\\InkStudio-" + token) as reply:
        if not user.SendMessageTimeoutW(window(pid), 0x4A, 0, c.byref(packet), 0x22, 12000, c.byref(result)):
            raise ValueError("画板未响应，请先核对当前画面再决定是否重试。")
        if not result.value:
            raise ValueError("未授权或已被接管。请在文件菜单授权本机 Agent。")
        if result.value != 1:
            raise ValueError("画板忙或协议不兼容。")
        n, m = struct.unpack_from("<II", reply)
        if not n or n + m + 8 > CAPACITY:
            raise ValueError("画板返回数据异常。")
        meta = json.loads(reply[8:8+n])
        if "error" in meta:
            raise ValueError(meta["error"])
        return meta, reply[8+n:8+n+m]


def obj(fields, required=()):
    return {"type": "object", "properties": fields, "required": list(required), "additionalProperties": False}


def array(items, low=1, high=1200):
    return {"type": "array", "items": items, "minItems": low, "maxItems": high}


number = {"type": "number"}
string = {"type": "string"}
flag = {"type": "boolean"}
color = {"type": "string", "enum": ["black", "red", "blue", "purple"]}
answer = obj({"text": string, "box": array(number, 4, 4), "color": color, "formula": flag}, ["text", "box"])
path = obj({"points": array(array(number, 2, 3), 1, 4000), "width": number, "color": color, "straight": flag}, ["points"])
ink = obj({"view": string, "answers": array(answer), "paths": array(path)}, ["view"])
config = obj({"color": {"enum": ["黑笔", "紫笔", "红笔", "荧光笔"]}, "theme": {"enum": ["浅色纸张", "墨绿黑板", "深灰夜览"]},
              "pen": {"enum": ["钢笔", "圆珠笔", "粉笔"]}, "width": number, "pressure": flag, "shapeHold": flag, "guide": flag,
              "shortcuts": {"type": "object", "additionalProperties": {"oneOf": [string, array(string, 2, 2)]}}})
coords = "按截图分别归一化到 0..1000，原点左上，向右向下。box=[左,上,右,下]，文字用 Unicode，换行分步。formula=true 时用单行公式，支持 \\frac{a}{b}、\\sqrt{x}、x^{2}、x_{i}。paths 由 [x,y,可选压力0.05到1] 组成，width 为画面高度千分比。"
TOOLS = {
    "inspect_board": ("inspect", "获取当前公开画面 PNG 和 view。执行写入、撤销或移动后必须重新观察。", obj({})),
    "preview_board": ("preview", "返回叠加后的 PNG 和笔迹占用范围，不修改板书。" + coords, ink),
    "write_board": ("ink", "直接写入一批原生笔迹。先看图找空白。至少提供 answers 或 paths 之一。" + coords, ink),
    "navigate_board": ("navigate", "指定页码，或移动视口 dx/dy（千分比）和缩放 zoom（0.5 到 2）。",
                       obj({"view": string, "page": {"type": "integer"}, "dx": number, "dy": number, "zoom": number}, ["view"])),
    "insert_space": ("space", "将 y 以下的内容下移 height。单位为画面高度千分比。", obj({"view": string, "y": number, "height": number}, ["view", "y", "height"])),
    "undo_board": ("undo", "撤销本次授权中最近一次连续的 Agent 编辑。", obj({"view": string}, ["view"])),
    "get_settings": ("settings", "获取笔型、笔色、底色、压感和快捷键，不含凭据。", obj({})),
    "configure_inkstudio": ("configure", "向教师提议更改偏好。用 get_settings 的准确动作名，字符串改主键，双元素数组改主键和备用键。单个空字符串清除两键。等待确认。", config),
    "finish_board": ("finish", "任务结束后调用，解除本次授权。", obj({})),
}


def dispatch(method, params, pid):
    if params is None:
        params = {}
    if not isinstance(params, dict):
        raise ValueError("params must be an object")
    if method == "initialize":
        version = params.get("protocolVersion")
        if version not in ("2024-11-05", "2025-03-26", "2025-06-18", "2025-11-25"):
            version = "2025-06-18"
        return {"protocolVersion": version, "capabilities": {"tools": {}}, "serverInfo": {"name": "inkstudio", "version": "1.0"}}
    if method == "ping":
        return {}
    if method == "tools/list":
        return {"tools": [{"name": k, "description": desc, "inputSchema": schema} for k, (_, desc, schema) in TOOLS.items()]}
    if method != "tools/call":
        raise LookupError()
    name, args = params["name"], params.get("arguments", {})
    if args is None:
        args = {}
    action, _, schema = TOOLS[name]
    if not isinstance(args, dict) or set(args) - schema["properties"].keys() or not set(schema["required"]) <= args.keys():
        raise ValueError("无效工具参数")
    try:
        meta, png = request(dict(args, action=action), pid)
        content = [{"type": "text", "text": json.dumps(meta, ensure_ascii=False)}]
        if png:
            content.append({"type": "image", "data": base64.b64encode(png).decode(), "mimeType": "image/png"})
        return {"content": content}
    except (ValueError, OSError) as exc:
        return {"isError": True, "content": [{"type": "text", "text": str(exc)}]}


def serve(pid):
    for line in sys.stdin.buffer:
        if not line.strip():
            continue
        response = {"jsonrpc": "2.0", "id": None}
        try:
            rpc = json.loads(line)
            if not isinstance(rpc, dict) or rpc.get("jsonrpc") != "2.0":
                raise ValueError()
            if "id" not in rpc:
                continue
            response["id"] = rpc["id"]
            response["result"] = dispatch(rpc["method"], rpc.get("params", {}), pid)
        except json.JSONDecodeError:
            response["error"] = {"code": -32700, "message": "Parse error"}
        except (KeyError, TypeError, AttributeError, ValueError, RecursionError):
            response["error"] = {"code": -32602, "message": "Invalid parameters"}
        except LookupError:
            response["error"] = {"code": -32601, "message": "Method not found"}
        print(json.dumps(response, ensure_ascii=True), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--pid", type=int)
    parser.add_argument("--send", type=Path, help="JSON file with tool name and arguments")
    parser.add_argument("--png", type=Path, help="new file for a returned image")
    args = parser.parse_args()
    if args.send:
        sys.stdout.reconfigure(encoding="utf-8")
        packet = json.loads(args.send.read_text(encoding="utf-8-sig"))
        if args.png and (args.png.exists() or packet.get("name") not in ("inspect_board", "preview_board")):
            parser.error("--png requires a new file and an image-returning tool")
        result = dispatch("tools/call", packet, args.pid)
        print(result["content"][0]["text"])
        if len(result["content"]) > 1 and args.png:
            with args.png.open("xb") as out:
                out.write(base64.b64decode(result["content"][1]["data"]))
        raise SystemExit(int(result.get("isError", False)))
    serve(args.pid)
