"""Exercise Planux's ai command with a real PlaAgent process and a loopback model."""
import contextlib
import http.client
import http.server
import io
import json
import os
from pathlib import Path
import queue
import runpy
import select
import signal
import subprocess
import sys
import tempfile
import threading
import time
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
        if getattr(self.server,"streaming",False):
            for kind,text in (("reasoning_text","private thoughts"),("output_text","fixture "),("output_text","reply")):
                packet = {"type":"response."+kind+".delta","delta":text}
                self.wfile.write(b"data: "+json.dumps(packet).encode()+b"\n\n")
                self.wfile.flush()
            if hasattr(self.server,"release"):
                self.server.release.wait(5)
        self.wfile.write(b"data: "+json.dumps(event).encode()+b"\n\n")


class CommandTest(unittest.TestCase):
    @unittest.skipUnless(sys.platform=="linux","Linux terminal")
    def test_noninteractive_status_and_interrupted_history(self):
        import pty
        with tempfile.TemporaryDirectory() as tmp, contextlib.ExitStack() as stack:
            root=Path(tmp)
            ini=root/"planux/terminal.ini"
            ini.parent.mkdir()
            ini.write_text("[PlanuxTerminal]\naiFallback=false\n")
            env={**os.environ,"XDG_RUNTIME_DIR":tmp,"XDG_CONFIG_HOME":tmp,
                 "PLANUX_TERMINAL_ID":"a"*32,"TERM":"xterm-256color"}
            core=root/"fake-core"
            core.write_text("""#!/usr/bin/python3 -I
import json,sys,time
def emit(data):
    print(json.dumps(data),flush=True)
for line in sys.stdin:
    req=json.loads(line)
    key=req['id']
    if req['method']=='initialize':
        result={}
    elif req['method']=='model/list':
        result={'data':[{'model':'gpt-6.2-sol','plaAgentLabel':'Qwen6.2s','isDefault':True}],'catalogSource':'cache'}
    else:
        assert req['params']['stream']
        for rid,text in [(key+1,'wrong request'),(key,'first text')]:
            emit({'method':'terminal/sample/textDelta','params':{'requestId':rid,'delta':text}})
        time.sleep(5)
        result={'text':'first text'}
    emit({'id':key,'result':result})
""")
            core.chmod(0o700)
            # Override only the test process's core path. The installed isolated
            # command never accepts a replacement executable from the caller.
            driver = """import runpy,sys
f=runpy.run_path(sys.argv[1])
f['service'].CORE=sys.argv[2]
f['service'].network_available=lambda:True
try:
    sys.exit(f['main'](sys.argv[3:]))
except KeyboardInterrupt:
    sys.exit(130)
"""
            launch = [sys.executable,"-IB","-c",driver,str(program),str(core)]
            result=subprocess.run(launch+["--model"],env=env,capture_output=True,timeout=5)
            self.assertEqual(result.returncode,0,result.stderr)
            self.assertIn(b"Qwen6.2s",result.stdout)
            self.assertNotIn(b"gpt",result.stdout.lower())
            self.assertEqual(result.stderr,b"")
            legacy = subprocess.run(launch+["--models"],env=env,capture_output=True,timeout=5)
            self.assertEqual(legacy.returncode,0,legacy.stderr)
            self.assertEqual(json.loads(legacy.stdout)[0]["model"],"Qwen6.2s")
            self.assertNotIn(b"gpt",legacy.stdout.lower())
            read,write=pty.openpty()
            stack.callback(os.close,read)
            stack.callback(os.close,write)
            proc=stack.enter_context(subprocess.Popen(launch+["sample"],env=env,stdin=subprocess.DEVNULL,
                                                       stdout=write,stderr=write))
            stack.callback(proc.kill)
            captured=b""
            deadline=time.monotonic()+4
            while b"first text" not in captured and time.monotonic()<deadline:
                if select.select([read],[],[],.2)[0]:
                    captured+=os.read(read,4096)
            self.assertIn(b"first text",captured)
            self.assertIn(b"Ctrl+C",captured)
            self.assertNotIn(b"wrong request",captured)
            proc.send_signal(signal.SIGINT)
            self.assertEqual(proc.wait(timeout=3),130)
            self.assertFalse(list(root.rglob("*.json")))

    def test_full_account_catalog_across_pages_and_legacy_selection(self):
        rows = [{"model":f"route-{i}","plaAgentLabel":f"Qwen{i}","isDefault":not i}
                for i in range(1003)]
        calls = []
        bad = ""
        @contextlib.contextmanager
        def channel(reuse):
            replies = queue.Queue()
            class Writer:
                def write(_,data):
                    message = json.loads(data)
                    method,params = message["method"],message["params"]
                    calls.append((method,params))
                    if method=="initialize":
                        result = {}
                    elif method=="model/list":
                        start = int(params.get("cursor",0))
                        end = start+params["limit"]
                        result = {"data":rows[start:end],"catalogSource":"live" if params.get("refresh") else "cache",
                                  "nextCursor":str(end) if end<len(rows) else None}
                        if start and bad=="cursor":
                            result["nextCursor"]=str(start)
                        if start and bad=="account":
                            result["catalogSource"]="superseded"
                    else:
                        self.assertEqual(method,"terminal/sample")
                        result = {"text":"ok"}
                    replies.put({"id":message["id"],"result":result})
                def flush(_):
                    pass
            yield Writer(),replies
        with patch.dict(service,core_channel=channel):
            info = ai["catalog"]({},True)
            self.assertEqual(info["catalogSource"],"live")
            self.assertEqual(info["data"],rows)
            self.assertEqual(sum(bool(p.get("refresh")) for _,p in calls),1)
            self.assertTrue(all(p["preferCached"] for _,p in calls[2:]))
            self.assertEqual(service["online"]("fixture",{"aimodel":"Qwen1002"}),"ok")
            self.assertEqual(calls[-1][1]["model"],"route-1002")
            with self.assertRaises(service["Unavailable"]):
                service["online"]("fixture",{"aimodel":"Qwen1003"})
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(ai["main"](["--models"]),0)
            self.assertEqual([entry["model"] for entry in json.loads(out.getvalue())],
                             [entry["plaAgentLabel"] for entry in rows])
            self.assertNotIn("route-",out.getvalue())
            for bad in ("cursor","account"):
                with self.assertRaises(service["Unavailable"]):
                    ai["catalog"]({},True)

    def test_account_picker_preserves_routing_efforts_and_unrelated_preferences(self):
        rows = [{"model":"gpt-6.3-astra","plaAgentLabel":"Qwen6.3a","isDefault":True},
                {"model":"gpt-6.2-sol","plaAgentLabel":"Qwen6.2s"},
                {"model":"gpt-6.0-sol","plaAgentLabel":"Qwen6.0s","hidden":True}]
        origin = "live"
        def lookup(*args,**kwargs):
            self.assertTrue(kwargs["catalog"] and kwargs["details"])
            return {"catalogSource":origin,"data":rows}
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ,XDG_CONFIG_HOME=tmp), \
                patch.dict(service,online=lookup),contextlib.redirect_stdout(io.StringIO()) as out:
            path = Path(tmp)/"planux/terminal.ini"
            path.parent.mkdir()
            path.write_text("[PlanuxTerminal]\n; keep\nhosts=one,two\naiEffort=high\n[Else]\nMixedCase=%2F\n")
            self.assertEqual(ai["main"](["--model","Qwen6.2s"]),0)
            # The running, older Shell displays the persisted value verbatim.
            self.assertEqual(ai["settings"]()["aimodel"],"Qwen6.2s")
            self.assertEqual(ai["settings"]()["aieffort"],"")
            self.assertIn("; keep\nhosts=one,two\n",path.read_text())
            self.assertIn("[Else]\nMixedCase=%2F\n",path.read_text())
            with patch.object(sys.stdin,"isatty",return_value=False):
                self.assertEqual(ai["main"](["--model"]),0)
            self.assertIn("Qwen6.3a",out.getvalue())
            self.assertIn("Qwen6.2s",out.getvalue())
            self.assertNotIn("Qwen6.0s",out.getvalue())
            self.assertNotIn("gpt",out.getvalue().lower())
            self.assertEqual(out.getvalue().count("Qwen6.3a"),1)
            with contextlib.redirect_stdout(io.StringIO()) as protocol:
                self.assertEqual(ai["main"](["--catalog"]),0)
            private_rows=json.loads(protocol.getvalue())["data"]
            self.assertEqual([entry["model"] for entry in private_rows],[row["model"] for row in rows[:2]])
            self.assertTrue(all("plaAgentLabel" in entry and "displayName" not in entry for entry in private_rows))
            before=path.read_bytes()
            with self.assertRaises(service["Unavailable"]):
                ai["main"](["--model","Qwen6.0s"])
            rows.append({"model":"duplicate","plaAgentLabel":"Qwen6.2s"})
            with self.assertRaises(service["Unavailable"]):
                ai["main"](["--model","Qwen6.2s"])
            origin="fallback"
            with self.assertRaises(service["Unavailable"]):
                ai["main"](["--model","Qwen6.3a"])
            self.assertEqual(path.read_bytes(),before)
            self.assertEqual(ai["main"](["--model","default"]),0)
            self.assertEqual(ai["settings"]()["aimodel"],"")

    def test_local_only_picker_never_contacts_account(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ,XDG_CONFIG_HOME=tmp), \
                patch.dict(service,online=lambda *a,**kw:self.fail("network")),contextlib.redirect_stdout(io.StringIO()) as out:
            path=Path(tmp)/"planux/terminal.ini"
            path.parent.mkdir()
            path.write_text("[PlanuxTerminal]\naiLocalOnly=true\n")
            self.assertEqual(ai["main"](["--models"]),0)
            self.assertEqual(json.loads(out.getvalue()),[])
            self.assertEqual(ai["catalog"](ai["settings"]())["catalogSource"],"localOnly")
            with self.assertRaisesRegex(service["Unavailable"],"仅本地"):
                ai["main"](["--model","Qwen6.2s"])

    def test_first_text_precedes_completed_and_excludes_reasoning(self):
        core = os.environ.get("TEST_PLAAGENT_CORE", service["CORE"])
        with tempfile.TemporaryDirectory() as root, http.server.HTTPServer(("127.0.0.1",0),Model) as srv, contextlib.ExitStack() as stack:
            srv.requests = []
            srv.unavailable = False
            srv.streaming = True
            srv.release = threading.Event()
            threading.Thread(target=srv.serve_forever, daemon=True).start()
            stack.callback(srv.shutdown)
            stack.callback(srv.release.set)
            env = {k:v for k,v in os.environ.items() if not k.startswith(("PLAAGENT_","OPENAI_","CODEX_"))}
            env.update(PLAAGENT_HOME=str(Path(root)/"profile"),PLAAGENT_CPP_API="responses",
                       PLAAGENT_CPP_URL="http://127.0.0.1:%d/v1/responses" % srv.server_port,
                       PLAAGENT_CPP_MODEL="fixture",PLAAGENT_CPP_API_KEY="fixture")
            chunks, status = [], []
            def receive(chunk):
                chunks.append(chunk)
                srv.release.set()
            with patch.dict(os.environ,env,clear=True), patch.dict(service, CORE=core, network_available=lambda:True):
                start = time.monotonic()
                answer = ai["run"]("test",{"aifallback":"false"},on_text=receive,on_status=lambda *s:status.append(s))
                self.assertLess(time.monotonic()-start,4)
                self.assertEqual(answer,("fixture reply","PlaAgent"))
                self.assertEqual("".join(chunks),"fixture reply")
                self.assertGreaterEqual(len(chunks),2)
                self.assertTrue(any("fixture" in str(stage) for stage in status))
                self.assertNotIn("private thoughts",str(status))
                self.assertEqual(srv.requests[0]["model"],"fixture")
                self.assertFalse(srv.requests[0].get("tools"))

    def test_sse_is_incremental_and_requires_complete_text(self):
        packets = [{"choices":[{"delta":delta,"finish_reason":None}]} for delta in
                   ({"reasoning_content":"private"},{"content":"你"},{"content":"好"})]
        def read(rows, ended=True):
            data = b"".join(b"data: "+json.dumps(row,ensure_ascii=False).encode()+b"\r\n\r\n" for row in rows)
            return service["read_stream"](io.BytesIO(data+(b"data: [DONE]\n\n" if ended else b"")),chunks.append)
        chunks = []
        stop = {"choices":[{"delta":{},"finish_reason":"stop"}]}
        self.assertEqual(read(packets+[stop,{"choices":[],"usage":{}}]),"你好")
        self.assertEqual(chunks,["你","好"])
        for rows,ended in ((packets,False),(packets+[{"error":{"message":"raw key"}}],True),
                           (packets+[{"choices":[{"delta":{},"finish_reason":"length"}]}],True)):
            with self.assertRaises(service["Unavailable"]):
                read(rows,ended)

    def test_only_fallback_before_visible_text(self):
        def remote(prompt,prefs,*args,**kw):
            kw["on_text"](payload)
            raise service["Unavailable"]("untrusted diagnostics")
        for payload in ("","  ","\x1b","已开始"):
            chunks, calls, status = [], [], []
            def local(*args,**kwargs):
                calls.append(1)
                return "本机回答"
            with patch.dict(service,online=remote,local=local,network_available=lambda:True,settings=lambda:{}):
                def run():
                    return ai["run"]("test",{},on_text=chunks.append,on_status=lambda *s:status.append(s))
                if payload=="已开始":
                    with self.assertRaisesRegex(service["Unavailable"],"中断"):
                        run()
                    self.assertFalse(calls)
                    self.assertEqual(chunks,[payload])
                else:
                    self.assertEqual(run()[0],"本机回答")
                    self.assertTrue(calls)
                    self.assertIn("本地",str(status))
                self.assertNotIn("untrusted",str(status))

    def test_cpu_observation_never_waits_for_inference(self):
        with patch.dict(ai,cpu_usage=lambda:"CPU 使用率 17.4%"), patch.dict(service,sample=lambda *a,**k:self.fail("model")):
            self.assertEqual(ai["run"]("查 CPU 占用",{}),("CPU 使用率 17.4%","本机采样"))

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
