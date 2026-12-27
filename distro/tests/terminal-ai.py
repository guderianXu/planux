"""Exercise Planux's ai command with a real PlaAgent process and a loopback model."""
import contextlib
import http.client
import http.server
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

program = Path(__file__).resolve().parents[1]/"package/planux-desktop-preview/terminal/ai"
ai = runpy.run_path(str(program))["run"].__globals__
service = vars(ai["service"])


class Model(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        req = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        self.server.requests.append(req)
        if self.server.unavailable:
            self.send_error(401)
            return
        reply = "git status" if "git sta" in str(req) else "fixture reply"
        if self.path == "/v1/chat/completions":
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"choices": [{"message":{"content":reply},
                                                       "finish_reason":"stop"}]}).encode())
            return
        event = {"type":"response.completed", "response":{"status":"completed","output":[
            {"type":"message","role":"assistant","content":[{"type":"output_text","text":reply}]}]}}
        self.send_response(200)
        self.send_header("Content-Type","text/event-stream")
        self.end_headers()
        self.wfile.write(b"data: "+json.dumps(event).encode()+b"\n\n")


class CommandTest(unittest.TestCase):
    def test_gpu_identity_and_filtering(self):
        parse = service["parse_devices"]
        def row(number, uid, kind="DISCRETE_GPU", name="Example GPU"):
            return (f"GPU{number}:\n\tdeviceType = PHYSICAL_DEVICE_TYPE_{kind}\n"
                    f"\tdeviceName = {name}\n\tdeviceUUID = {uid}\n\tdriverUUID = ignored\n")
        first = "12345678-1234-5678-90AB-CDEF12345678"
        key = "vulkan:" + first.lower().replace("-", "")
        second = "b"*32
        data = (row(0, "a"*32, "CPU", "Software") + row(1, second, "INTEGRATED_GPU")
                + row(2, first) + row(3, first) + row(4, "0"*32)
                + row(5, "bad") + row(6, "c"*32, name="\x1b[31mGPU"))
        self.assertEqual(parse(data), [{"id":"vulkan:"+second, "name":"Example GPU", "index":1},
                                       {"id":key, "name":"Example GPU", "index":2}])
        summary = row(1, second, name="Unsupported") + row(3, first)
        supported = "Available devices:\n  Vulkan0: Example GPU (8188 MiB, 7500 MiB free)\n"
        outputs = [subprocess.CompletedProcess([], 0, text.encode()) for text in (summary, supported)]
        with patch.object(os, "access", return_value=True), patch.object(subprocess, "run", side_effect=outputs):
            self.assertEqual(service["gpu_devices"](), [{"id":key, "name":"Example GPU", "index":3}])
        for ordinal in (0, 2, 12):
            with patch.dict(service, gpu_devices=lambda:parse(row(ordinal, first))), \
                 patch.dict(os.environ, GGML_VK_VISIBLE_DEVICES="0,1", VK_DRIVER_FILES="/tmp/custom"):
                env = service["gpu_environment"](key)
                self.assertEqual(env["GGML_VK_VISIBLE_DEVICES"], str(ordinal))
                self.assertNotIn("VK_DRIVER_FILES", env)
        with patch.dict(service, gpu_devices=lambda:parse(row(1, second))):
            with self.assertRaises(service["DeviceUnavailable"]):
                service["gpu_environment"](key)
        for bad in ("vulkan:0", "../other", "vulkan:"+"b"*32+"/a", "cuda:1", ""):
            with self.assertRaises(service["DeviceUnavailable"]):
                service["gpu_socket"](Path("/tmp"), bad)

    def test_worker_options_and_device_routing(self):
        key = "vulkan:"+"f"*32
        sock = service["gpu_socket"](Path("/tmp"), key)
        self.assertNotEqual(sock, service["gpu_socket"](Path("/tmp"), "vulkan:"+"1"*32))
        gpu = service["worker_args"](sock, True)
        self.assertEqual(gpu[0], service["VULKAN_SERVER"])
        for flag, value in (("--device","Vulkan0"),("-ngl","all"),("--split-mode","none"),
                            ("--main-gpu","0"),("--fit","off"),("--host",str(sock))):
            self.assertEqual(gpu[gpu.index(flag)+1],value)
        with patch.dict(service, gpu_devices=lambda:self.fail("CPU unexpectedly probed Vulkan")):
            args = service["worker_args"](Path("/tmp/llm.sock"))
            self.assertEqual(args[args.index("-ngl")+1],"0")
            self.assertNotIn("--device",args)
        used = []
        def local(prompt, prefs, *args):
            used.append(prefs["inferencedevice"])
            return "git status" if args[0] else "ok"
        with tempfile.TemporaryDirectory() as temp, patch.dict(os.environ,XDG_CONFIG_HOME=temp), \
             patch.dict(service,local=local,online=lambda *_:self.fail("no network")):
            config = Path(temp)/"planux/ai.ini"
            config.parent.mkdir()
            service["request"]({"prompt":"test"})
            config.write_text(f"[PlanuxAI]\ninferenceDevice={key}\n")
            self.assertEqual(service["request"]({"prompt":"test","provider":"llama.cpp"})["text"],"ok")
            self.assertEqual(ai["run"]("git sta",{"ailocalonly":"true"},True)[0],"tus")
            config.write_text("[PlanuxAI]\ninferenceDevice=cpu\n")
            ai["run"]("test",{"ailocalonly":"true"})
        self.assertEqual(used,["cpu",key,key,"cpu"])

    def test_unavailable_gpu_does_not_change_providers(self):
        device = "vulkan:"+"c"*32
        def unavailable(*_):
            raise service["DeviceUnavailable"]("GPU missing")
        with patch.dict(service, settings=lambda:{"inferencedevice":device}, local=unavailable,
                        online=lambda *_:self.fail("remote fallback"), loopback=lambda *_:self.fail("loopback")):
            with self.assertRaisesRegex(service["DeviceUnavailable"], "GPU missing"):
                service["request"]({"prompt":"test"})
        with patch.object(os, "access", return_value=True), \
             patch.object(subprocess, "run", side_effect=subprocess.TimeoutExpired("vulkaninfo", 5)):
            with self.assertRaisesRegex(service["DeviceUnavailable"], "Vulkan"):
                service["gpu_devices"]()

    def test_local_cpu_dispatch(self):
        select = service["local_server"]
        generic, fast = service["SERVER"], service["AVX2_SERVER"]
        flags = service["AVX2_FLAGS"]
        full = "flags\t: " + " ".join(sorted(flags)) + "\n"
        with patch.object(os, "access", return_value=False), \
             patch.object(Path, "read_text", side_effect=AssertionError("no accelerated binary")):
            self.assertEqual(select(), generic)
        with patch.object(os, "access", return_value=True):
            with patch.object(Path, "read_text", return_value=full + full):
                self.assertEqual(select(), fast)
            for flag in flags:
                mixed = full + "flags : " + " ".join(sorted(flags - {flag}))
                with self.subTest(missing=flag), patch.object(Path, "read_text", return_value=mixed):
                    self.assertEqual(select(), generic)
            with patch.object(Path, "read_text", return_value=""):
                self.assertEqual(select(), generic)
            with patch.object(Path, "read_text", side_effect=PermissionError):
                self.assertEqual(select(), generic)

    def test_routing(self):
        core = os.environ.get("TEST_PLAAGENT_CORE", service["CORE"])
        self.assertTrue(Path(core).is_file(), core)
        with tempfile.TemporaryDirectory() as root, http.server.HTTPServer(("127.0.0.1",0),Model) as srv, contextlib.ExitStack() as stack:
            srv.requests = []
            srv.unavailable = False
            threading.Thread(target=srv.serve_forever, daemon=True).start()
            stack.callback(srv.shutdown)
            env = {k:v for k,v in os.environ.items() if not k.startswith(("PLAAGENT_","OPENAI_","CODEX_"))}
            env.update(PLAAGENT_HOME=str(Path(root)/"profile"),PLAAGENT_CPP_API="responses",
                       PLAAGENT_CPP_URL="http://127.0.0.1:%d/v1/responses" % srv.server_port,
                       PLAAGENT_CPP_MODEL="fixture",PLAAGENT_CPP_API_KEY="fixture")
            with patch.dict(os.environ,env,clear=True), patch.dict(service,CORE=core,settings=lambda:{},local=lambda *_:"offline"):
                self.assertEqual(service["online"]("",{},catalog=True)[0]["id"],"fixture")
                opts = {"aimodel":"fixture","aieffort":"medium"}
                self.assertEqual(service["online"]("who",opts),"fixture reply")
                self.assertEqual(ai["run"]("git sta",opts,True),("tus","PlaAgent"))
                self.assertEqual(len(srv.requests),2)
                for req in srv.requests:
                    self.assertEqual(req["model"],"fixture")
                    self.assertEqual(req["reasoning"]["effort"],"medium")
                    self.assertFalse(req.get("tools"))
                srv.unavailable=True
                self.assertEqual(ai["run"]("test",opts)[0],"offline")
                before=len(srv.requests)
                self.assertEqual(ai["run"]("test",{"ailocalonly":"true"})[0],"offline")
                for prefix in ["git --token SECRET","ssh host","ls /private/file","git sta\npwd","echo pass","git --password"]:
                    ai["run"](prefix,opts,True)
                self.assertEqual(len(srv.requests),before)

    def test_offline_and_observations(self):
        with patch.dict(service,network_available=lambda:False, settings=lambda:{},
                        online=lambda *_:self.fail("offline request sent"),
                        local=lambda *_:"CPU 使用率是 99%"), patch.dict(ai,cpu_usage=lambda:"CPU 使用率 17.4%"):
            self.assertEqual(ai["run"]("查 CPU 占用",{})[0],"CPU 使用率 17.4%")
            self.assertEqual(ai["run"]("test",{"aifallback":"false"}),("",""))
        paths=["/home/u/notes","/home/u/mc_java_cpp"]
        with patch.dict(ai,game_projects=lambda:paths), patch.dict(service,network_available=lambda:True,online=lambda *_:"2"):
            answer,_=ai["run"]("请找一下我的游戏在哪个目录",{})
            self.assertEqual(answer.splitlines()[1:],list(reversed(paths)))
        with tempfile.TemporaryDirectory() as folder, patch.object(Path,"cwd",return_value=Path(folder)):
            git=Path(folder)/".git"
            git.mkdir()
            (git/"HEAD").write_text("ref: refs/heads/main\n")
            self.assertEqual(ai["project_suffix"]("git push")," origin main")
            build=Path(folder)/"build"
            build.mkdir()
            (build/"CMakeCache.txt").touch()
            self.assertEqual(ai["project_suffix"]("cmake --bu"),"ild build --parallel")

    def test_shared_backends(self):
        with tempfile.TemporaryDirectory() as root, http.server.HTTPServer(("127.0.0.1",0), Model) as srv, contextlib.ExitStack() as stack:
            srv.requests = []
            srv.unavailable = False
            threading.Thread(target=srv.serve_forever,daemon=True).start()
            stack.callback(srv.shutdown)
            stack.enter_context(patch.dict(os.environ, XDG_CONFIG_HOME=root))
            config = Path(root)/"planux/ai.ini"
            config.parent.mkdir()
            config.write_text("[PlanuxAI]\nbackend=ollama\nollamaModel=custom:2b\n")
            connection = http.client.HTTPConnection
            ports = []

            def connect(host, port, timeout):
                self.assertEqual(host,"127.0.0.1")
                ports.append(port)
                return connection(host,srv.server_port,timeout=timeout)

            stack.enter_context(patch.object(http.client,"HTTPConnection",connect))
            stack.enter_context(patch.dict(service, online=lambda *_:self.fail("unexpected PlaAgent call"),
                                          local=lambda *_:"fallback"))
            request = service["request"]
            self.assertEqual(request({"prompt":"test"}),{"source":"Ollama · custom:2b","text":"fixture reply"})
            self.assertEqual(srv.requests[0]["model"],"custom:2b")
            self.assertEqual(request({"prompt":"test","provider":"strata","effort":"medium"})["source"],"Strata · default")
            self.assertEqual(srv.requests[-1]["reasoning_effort"],"medium")
            config.write_text("[PlanuxAI]\nbackend=strata\n")
            self.assertEqual(ai["run"]("git sta",{"ailocalonly":"true"},True),("tus","Strata · default"))
            self.assertEqual(srv.requests[-1]["reasoning_effort"],"off")
            self.assertEqual(ports,[11434,8080,8080])
            srv.unavailable=True
            self.assertEqual(request({"prompt":"test"})["text"],"fallback")
            with self.assertRaises(service["Unavailable"]):
                request({"prompt":"test","provider":"strata"})
            self.assertEqual(request({"prompt":"test","provider":"llama.cpp"})["text"],"fallback")
            self.assertEqual(len(ports),5)

    def test_context_isolation_and_cli(self):
        def local(prompt,*_):
            self.assertNotIn("remote_context",prompt)
            self.assertIn("local_context",prompt)
            return "answer"
        with patch.dict(service,settings=lambda:{},online=lambda *_:"",network_available=lambda:True,local=local):
            history={"PlaAgent":[["remote_context",""]],service["BUILTIN"]:[["local_context",""]]}
            self.assertEqual(ai["run"]("test",{},history=history)[0],"answer")
        for invalid in (b"{}",b'{"provider":"bogus","prompt":"test"}',b"x"*131073):
            result = subprocess.run([sys.executable,"-I",service["__file__"]],input=invalid,capture_output=True,timeout=5)
            self.assertEqual(result.returncode,1)
            self.assertIn("error", json.loads(result.stdout))

    def test_constraints(self):
        self.assertEqual(ai["suffix"]("git sta","git status"),"tus")
        for invalid in ["ls", "git status\ntouch bad","git status; whoami","git sta\x1b[31m","git status | bash"]:
            self.assertEqual(ai["suffix"]("git sta",invalid),"")
        self.assertEqual(service["local_body"]("test","high")["reasoning_budget_tokens"],768)
        self.assertEqual(service["local_body"]("test","high",True,"git sta")["reasoning_budget_tokens"],0)
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)/"Documents"
            folder.mkdir()
            self.assertEqual(ai["path_suffix"]("cd "+str(folder)[:-3]),"nts/")
            (Path(d)/"DocumentsBackup").mkdir()
            self.assertEqual(ai["path_suffix"]("cd "+str(folder)[:-3]),"")
            with patch.dict(os.environ,XDG_CONFIG_HOME=d):
                cfg=Path(d)/"planux/terminal.ini"
                cfg.parent.mkdir()
                cfg.write_text("[PlanuxTerminal]\naiModel=xyz\naiEffort=low\naiCompletion=false\n")
                self.assertEqual(ai["settings"]()["aimodel"],"xyz")
                self.assertEqual(ai["settings"]()["aicompletion"],"false")


if __name__ == "__main__":
    unittest.main()
