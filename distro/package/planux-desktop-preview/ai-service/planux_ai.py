#!/usr/bin/python3 -I
"""Planux per-user text inference. One JSON request per invocation, no tools or shell."""
import configparser
import contextlib
import http.client
import json
import os
from pathlib import Path
import queue
import re
import signal
import socket
import subprocess
import sys
import threading
import time

CORE = "/usr/libexec/plaagent-core"
SERVER = "/usr/libexec/planux-llama-server"
AVX2_SERVER = SERVER + "-avx2"
VULKAN_SERVER = SERVER + "-vulkan"
WORKER_ENV = {"PATH": "/usr/bin:/bin", "LANG": "C.UTF-8"}
GPU_IDLE = 45
AVX2_FLAGS = frozenset(("sse4_2", "avx", "avx2", "f16c", "fma", "bmi2"))
WEIGHTS = "/usr/share/planux/ai/Qwen3.8-2B-Q4_K_M.gguf"
LOCAL_BUDGET = {"none": 0, "low": 128, "medium": 384, "high": 768}


def private_dir():
    path = Path(os.environ.get("XDG_RUNTIME_DIR") or "/tmp") / ("planux-ai-" + str(os.getuid()))
    path.mkdir(mode=0o700, exist_ok=True)
    if path.is_symlink() or not path.is_dir() or path.stat().st_uid != os.getuid() or path.stat().st_mode & 0o077:
        raise OSError("AI 用户目录权限不正确")
    return path


def plain(s):
    return "".join(c for c in s if c in "\n\t" or c.isprintable())


class Unavailable(Exception):
    pass


class DeviceUnavailable(Unavailable):
    """An explicit device choice must not silently fall back to another device."""


def parse_devices(summary):
    """Keep the physical Vulkan ordinal for this launch, and only persist the UUID."""
    devices = {}
    for ordinal, block in re.findall(r"^GPU([0-9]{1,4}):\s*$(.*?)(?=^GPU[0-9]+:|\Z)",
                                     summary, re.MULTILINE | re.DOTALL):
        fields = {k.strip(): v.strip() for line in block.splitlines() if "=" in line
                  for k, v in [line.split("=", 1)]}
        if fields.get("deviceType") not in ("PHYSICAL_DEVICE_TYPE_DISCRETE_GPU",
                                             "PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU"):
            continue
        name = fields.get("deviceName", "")
        uid = fields.get("deviceUUID", "").lower().replace("-", "")
        if (not 0 < len(name) <= 256 or not name.isprintable()
                or not re.fullmatch("[a-f0-9]{32}", uid) or uid == "0"*32):
            continue
        # Several ICDs can expose the same physical adapter. Show it only once.
        key = "vulkan:" + uid
        devices.setdefault(key, {"id": key, "name": name, "index": int(ordinal)})
    return list(devices.values())


def gpu_devices():
    """Enumerate only on a settings request or a cold GPU start, never on the CPU path."""
    if not os.access(VULKAN_SERVER, os.X_OK):
        raise DeviceUnavailable("未安装 Vulkan 推理程序，请选择 CPU")

    def probe(args):
        reply = subprocess.run(args, env=WORKER_ENV, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=4, check=True)
        return reply.stdout.decode("utf-8", errors="replace")

    try:
        devices = parse_devices(probe(["/usr/bin/vulkaninfo", "--summary"]))
        if not devices:
            return []
        # Use ggml's own capability check before allowing a manual visibility mask.
        # Its default ordering may skip unsupported devices or duplicate drivers.
        listing = probe([VULKAN_SERVER, "--offline", "--list-devices"])
        names = set(re.findall(r"^\s*Vulkan[0-9]+: (.+) \([0-9]+ MiB,", listing, re.MULTILINE))
        return [row for row in devices if row["name"] in names]
    except (OSError, subprocess.SubprocessError) as exc:
        raise DeviceUnavailable("无法读取 Vulkan 显卡，请检查驱动或选择 CPU") from exc


def gpu_environment(device):
    for gpu in gpu_devices():
        if gpu["id"] == device:
            # ggml renumbers the single visible device as Vulkan0.
            return {**WORKER_ENV, "GGML_VK_VISIBLE_DEVICES": str(gpu["index"])}
    raise DeviceUnavailable("所选 GPU 不可用，请在终端 AI 设置中重新选择显卡或 CPU")


def network_available():
    """Skip remote waits on a disconnected Linux host. Never ping third parties."""
    if sys.platform != "linux" or any(os.environ.get(k) for k in
            ("PLAAGENT_CPP_URL","PLAAGENT_CPP_PROFILE","HTTPS_PROXY","https_proxy")):
        return True
    try:
        for row in Path("/proc/net/route").read_text().splitlines()[1:]:
            fields = row.split()
            if len(fields)>=8 and fields[0]!="lo" and fields[1]==fields[7]=="00000000" and int(fields[3],16)&1:
                return True
        ipv6 = Path("/proc/net/ipv6_route")
        if ipv6.exists():
            for row in ipv6.read_text().splitlines():
                fields = row.split()
                if fields and fields[-1]!="lo" and fields[1]=="00" and fields[0]=="0"*32:
                    return True
        return False
    except (OSError,ValueError,IndexError):
        return True


def online(prompt, prefs, completion=False, catalog=False):
    """Use the same account and provider routing as PlaAgent. No shell thread or tools."""
    with subprocess.Popen([CORE, "app-server", "--listen", "stdio://", "--desktop"],
                          cwd=Path.home(), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL) as process:
        replies = queue.Queue()

        def reader():
            try:
                for line in process.stdout:
                    item = json.loads(line)
                    if "id" in item and "method" not in item:
                        replies.put(item)
            except (OSError, ValueError):
                pass
            finally:
                replies.put(None)

        worker = threading.Thread(target=reader, daemon=True)
        worker.start()
        deadline = time.monotonic() + (4 if completion else 8 if catalog else 35)

        def call(index, method, params):
            data = {"id": index, "method": method, "params": params}
            process.stdin.write(json.dumps(data, ensure_ascii=False).encode() + b"\n")
            process.stdin.flush()
            response = replies.get(timeout=max(0, deadline-time.monotonic()))
            if not isinstance(response,dict) or response.get("id") != index or not isinstance(response.get("result"),dict):
                raise Unavailable("PlaAgent 请求未完成")
            return response["result"]

        try:
            call(1, "initialize", {})
            # Each short-lived core validates account model IDs against its
            # own catalog. Populate it before selecting a non-default model.
            models = call(2, "model/list", {"preferCached": True})["data"]
            if catalog:
                return models
            params = {"prompt": prompt, "completion": completion, "effort": prefs.get("aieffort", "")}
            if prefs.get("aimodel"):
                params["model"] = prefs["aimodel"]
            return call(3, "terminal/sample", params)["text"]
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=1)
                except subprocess.TimeoutExpired:
                    process.kill()
            worker.join(timeout=1)


class UnixHTTP(http.client.HTTPConnection):
    """Private Unix socket only. No proxy, TCP listener or network download."""
    def __init__(self, path, timeout):
        super().__init__("localhost", timeout=timeout)
        self.path = path

    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(self.timeout)
        self.sock.connect(self.path)


def local_body(prompt, level, completion=False, prefix=""):
    budget = LOCAL_BUDGET.get(level, 0) if not completion else 0
    body = {"messages": [{"role": "user", "content": prompt}], "temperature": 0,
            "max_tokens": budget+640 if not completion else 56,
            "chat_template_kwargs": {"enable_thinking": bool(budget)},
            "reasoning_budget_tokens": budget, "cache_prompt": True}
    if completion:
        # Constrain small models to one shell line. Still validate the returned prefix.
        body["grammar"] = 'root ::= ' + json.dumps(prefix) + r' [a-zA-Z0-9_./~+@:, %\-]+'
        body["stop"] = ["\n"]
    return body


def query(sock, route, timeout, data=None):
    with contextlib.closing(UnixHTTP(str(sock), timeout=timeout)) as connection:
        connection.request("GET" if data is None else "POST", route,
                           None if data is None else json.dumps(data).encode(),
                           {"Content-Type": "application/json"})
        response = connection.getresponse()
        if response.status != 200:
            raise Unavailable("本地模型尚未就绪")
        return json.loads(response.read(1048576))


def local_server():
    """Pick the accelerated build only when every online CPU exposes its full ISA."""
    if os.access(AVX2_SERVER, os.X_OK):
        try:
            flags = [set(line.partition(":")[2].split())
                     for line in Path("/proc/cpuinfo").read_text(encoding="ascii").splitlines()
                     if line.partition(":")[0].strip() == "flags"]
            if flags and all(AVX2_FLAGS <= cpu for cpu in flags):
                return AVX2_SERVER
        except (OSError, UnicodeError):
            pass
    return SERVER


def worker_args(sock, gpu=False):
    """Pin all model layers to one adapter or disable GPU offload entirely."""
    args = [VULKAN_SERVER if gpu else local_server(), "-m", WEIGHTS, "--host", str(sock),
            "--offline", "--no-ui", "-t", str(min(8, os.cpu_count() or 2)), "-c", "4096",
            "--parallel", "1", "--cache-ram", "0"]
    if gpu:
        return args + ["--device", "Vulkan0", "-ngl", "all", "--split-mode", "none",
                       "--main-gpu", "0", "--fit", "off"]
    return args + ["-ngl", "0", "--sleep-idle-seconds", "180"]


def gpu_socket(root, device):
    """Use a distinct, bounded Unix socket name for each validated GPU ID."""
    if not re.fullmatch(r"vulkan:[a-f0-9]{32}", device):
        raise DeviceUnavailable("无效的推理设备，请在终端 AI 设置中重新选择")
    return root / ("vk-" + device[7:] + ".sock")


@contextlib.contextmanager
def gpu_lease(sock):
    """Hold a shared lease throughout startup, queuing and generation."""
    import fcntl
    with sock.with_suffix(".use").open("a") as lease:
        fcntl.flock(lease, fcntl.LOCK_SH)
        try:
            yield
        finally:
            os.utime(lease.fileno())


def serve_gpu(device):
    """Exit the whole Vulkan process after idling, releasing the driver context too."""
    import fcntl
    root = private_dir()
    sock = gpu_socket(root, device)
    with sock.with_suffix(".owner").open("a") as owner, sock.with_suffix(".use").open("a") as lease:
        try:
            fcntl.flock(owner, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return 0  # Another client started it before being cancelled.
        env = gpu_environment(device)
        sock.unlink(missing_ok=True)
        child = subprocess.Popen(worker_args(sock, True), cwd=root, umask=0o077, env=env,
                                 stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL)
        exited = threading.Event()

        def reap():
            child.wait()
            exited.set()

        threading.Thread(target=reap, daemon=True).start()
        try:
            delay = GPU_IDLE
            while not exited.wait(delay):
                try:
                    fcntl.flock(lease, fcntl.LOCK_EX | fcntl.LOCK_NB)
                except BlockingIOError:
                    delay = GPU_IDLE
                    continue
                idle = max(0, time.time() - os.fstat(lease.fileno()).st_mtime)
                if idle >= GPU_IDLE:
                    # Keep new requests out until this particular child has exited.
                    return 0
                delay = GPU_IDLE - idle
                fcntl.flock(lease, fcntl.LOCK_UN)
            return 1
        finally:
            if not exited.is_set():
                child.terminate()
                if not exited.wait(5):
                    child.kill()
                    exited.wait(2)
            sock.unlink(missing_ok=True)


def ensure_worker(sock, device):
    import fcntl
    root = sock.parent
    gpu = device != "cpu"
    # The first request starts a per-user process. Concurrent clients reuse it.
    with (sock.with_suffix(".lock") if gpu else root/"start.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        try:
            query(sock, "/health", 2)
        except (FileNotFoundError, ConnectionRefusedError):
            if gpu:
                args = [sys.executable, "-IB", __file__, "--serve-gpu", device]
                env = {**WORKER_ENV, "XDG_RUNTIME_DIR": str(root.parent)}
            else:
                sock.unlink(missing_ok=True)
                args, env = worker_args(sock), WORKER_ENV
            child = subprocess.Popen(args, cwd=root, start_new_session=True, umask=0o077,
                                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL, env=env)
            for _ in range(300):
                if child.poll() is not None and not (gpu and child.returncode == 0):
                    if gpu and child.returncode == 2:
                        raise DeviceUnavailable("所选 GPU 不可用，请检查驱动或在终端 AI 设置中选择 CPU")
                    if gpu:
                        raise DeviceUnavailable("GPU 推理启动失败，请检查显存或在终端 AI 设置中选择 CPU")
                    raise Unavailable("本地模型启动失败")
                try:
                    query(sock, "/health", 1)
                    break
                except (OSError, Unavailable, http.client.HTTPException):
                    time.sleep(.1)
            else:
                if child.poll() is None:
                    child.terminate()
                raise Unavailable("本地模型启动超时")
        except (Unavailable, TimeoutError):
            # A recently cancelled completion may have started the worker.
            # Wait for that process instead of racing a second cold start.
            for _ in range(250):
                try:
                    query(sock, "/health", 1)
                    break
                except (OSError, Unavailable, http.client.HTTPException):
                    time.sleep(.1)
            else:
                raise Unavailable("本地模型暂时无法响应")


def local(prompt, prefs, completion=False, prefix=""):
    if not Path(WEIGHTS).is_file() or not os.access(SERVER, os.X_OK):
        raise Unavailable("本机缺少内置模型或推理程序")
    root = private_dir()
    device = prefs.get("inferencedevice", "cpu")
    gpu = device != "cpu"
    sock = gpu_socket(root, device) if gpu else root/"llm.sock"
    with gpu_lease(sock) if gpu else contextlib.nullcontext():
        ensure_worker(sock, device)
        body = local_body(prompt, prefs.get("ailocaleffort", "none"), completion, prefix)
        answer = query(sock, "/v1/chat/completions", 24 if completion else 180, body)["choices"][0]
    if not isinstance(answer, dict) or answer.get("finish_reason") == "length":
        raise Unavailable("本地模型回答不完整")
    return answer["message"]["content"]


FAILURES = (OSError, ValueError, TypeError, KeyError, IndexError, http.client.HTTPException,
            queue.Empty, Unavailable, subprocess.SubprocessError)

BUILTIN = "本地 Qwen3.8 2B"


def settings():
    """Read only per-user local backend choices. Never inherit terminal history."""
    root = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home()/".config")
    ini = configparser.ConfigParser(interpolation=None, strict=False)
    try:
        ini.read(root/"planux/ai.ini", encoding="utf-8")
        return dict(ini["PlanuxAI"]) if ini.has_section("PlanuxAI") else {}
    except (OSError, ValueError, configparser.Error):
        return {}


def loopback(backend, model, prompt, effort, completion):
    """Talk only to explicitly configured local providers, without redirects or proxies."""
    port = {"ollama": 11434, "strata": 8080}[backend]
    body = {"messages": [{"role": "user", "content": prompt}], "model": model,
            "temperature": 0, "max_tokens": 56 if completion else 640 + LOCAL_BUDGET.get(effort, 0),
            "stream": False}
    if completion:
        body["stop"] = ["\n"]
    if backend == "strata":
        body["reasoning_effort"] = "off" if completion or effort == "none" else effort
    with contextlib.closing(http.client.HTTPConnection("127.0.0.1", port, timeout=8 if completion else 120)) as conn:
        conn.request("POST", "/v1/chat/completions", json.dumps(body).encode(),
                     {"Content-Type": "application/json"})
        response = conn.getresponse()
        if response.status != 200:
            raise Unavailable("本机模型服务不可用")
        choice = json.loads(response.read(1048576))["choices"][0]
        if not isinstance(choice, dict) or choice.get("finish_reason") not in ("stop", None):
            raise Unavailable("本机模型回复不完整")
        return choice["message"]["content"]


def sample(make_prompt, prefs, *, prefix="", allow_remote=True, validate=None, provider="auto"):
    """Return (accepted text, source) or empty strings. Construct context per source.

    Auto uses PlaAgent when permitted, then the configured loopback backend and
    the built-in worker. A forced backend never silently switches providers.
    """
    completion = bool(prefix)
    only_local = prefs.get("ailocalonly") == "true"
    routes = []
    if (provider in ("auto", "plaagent") and allow_remote and not only_local
            and (not completion or prefs.get("airemotecompletion") != "false") and network_available()):
        routes.append(("plaagent", "PlaAgent", ""))
    if provider != "plaagent" and (only_local or prefs.get("aifallback") != "false"):
        config = settings()
        backend = config.get("backend", "llama.cpp") if provider in ("auto", "local") else provider
        if backend in ("ollama", "strata"):
            model = config.get(backend+"model", "default" if backend == "strata" else "").strip()
            if model and len(model) <= 128 and model.isprintable():
                label = "Ollama" if backend == "ollama" else "Strata"
                routes.append((backend, label+" · "+model, model))
        if provider in ("auto", "local", "llama.cpp"):
            routes.append(("llama.cpp", BUILTIN, config.get("inferencedevice", "cpu")))
    for backend, source, model in routes:
        prompt = make_prompt(source)
        try:
            if backend == "plaagent":
                answer = online(prompt, prefs, completion)
            elif backend == "llama.cpp":
                answer = local(prompt, {**prefs, "inferencedevice": model}, completion, prefix)
            else:
                answer = loopback(backend, model, prompt, prefs.get("ailocaleffort", "none"), completion)
            if not isinstance(answer, str):
                continue
            answer = validate(answer) if validate else plain(answer).strip()
            if answer:
                return answer, source
        except DeviceUnavailable:
            raise
        except FAILURES as exc:
            if backend == "llama.cpp" and model != "cpu":
                raise DeviceUnavailable("GPU 推理未完成，请重试或在终端 AI 设置中选择 CPU") from exc
            continue
    return "", ""


def request(data):
    """Process an application request. Default to on-device inference unless explicitly opted in."""
    if not isinstance(data, dict):
        raise ValueError()
    prompt = data.get("prompt")
    provider = data.get("provider", "local")
    effort = data.get("effort", "none")
    if (not isinstance(prompt, str) or not prompt.strip() or len(prompt) > 16000
            or provider not in ("auto", "local", "plaagent", "llama.cpp", "ollama", "strata")
            or effort not in LOCAL_BUDGET):
        raise ValueError()
    prefs = {"ailocaleffort": effort, "aieffort": "" if effort == "none" else effort}
    answer, source = sample(lambda _: prompt, prefs, provider=provider)
    if not answer:
        raise Unavailable("模型不可用")
    return {"text": answer, "source": source}


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    try:
        if sys.argv[1:] == ["--devices"]:
            print(json.dumps({"devices": gpu_devices()}, ensure_ascii=False))
            sys.exit(0)
        if len(sys.argv) == 3 and sys.argv[1] == "--serve-gpu":
            try:
                sys.exit(serve_gpu(sys.argv[2]))
            except DeviceUnavailable:
                sys.exit(2)
        raw = sys.stdin.buffer.read(131073)
        if len(raw) > 131072:
            raise ValueError()
        print(json.dumps(request(json.loads(raw)), ensure_ascii=False))
    except FAILURES + (RecursionError,) as exc:
        print(json.dumps({"error": str(exc) if isinstance(exc, Unavailable) else "请求无效"}, ensure_ascii=False))
        sys.exit(1)
