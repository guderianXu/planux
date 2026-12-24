#!/usr/bin/env python3
"""Loopback model connection recovery tests. Pass --slow to exercise the real 60s timer."""
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

core = Path(sys.argv[1]).resolve()
signal.alarm(120)


def check(api, scenario, attempts, expected):
    bodies, times, notices, chunks = [], [], [], []

    class Fixture(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_POST(self):
            bodies.append(self.rfile.read(int(self.headers['Content-Length'])))
            times.append(time.monotonic())
            n = len(bodies)
            if scenario == 'timeout' and n == 1:
                time.sleep(65)
                return
            if scenario == 'disconnect' and n == 1:
                return
            if scenario in ('cancel', 'exhaust'):
                self.send_response(503)
                self.end_headers()
                return
            self.send_response(200)
            self.send_header('Content-Type', 'text/event-stream')
            self.end_headers()

            def emit(packet):
                self.wfile.write(('data: ' + json.dumps(packet) + '\n\n').encode())

            def chunk(value):
                if api == 'responses':
                    emit(dict(type='response.output_text.delta', delta=value))
                else:
                    emit(dict(choices=[dict(delta=dict(content=value))]))

            if scenario == 'tool-cut' and n == 1:
                emit(dict(choices=[dict(delta=dict(tool_calls=[dict(
                    index=0, id='unfinished', function=dict(name='request_user_input', arguments='{'))]))]))
                return
            if scenario in ('partial', 'changed') and n == 1:
                chunk('旧答案')
                self.wfile.write(b'data: {"type":')
                return
            if scenario == 'partial':
                chunk('旧')
                chunk('答案全文')
            else:
                chunk('新答案')
            if api == 'responses':
                emit(dict(type='response.completed', response=dict(status='completed')))
            else:
                self.wfile.write(b'data: [DONE]\n\n')

    with tempfile.TemporaryDirectory() as home, ThreadingHTTPServer(('127.0.0.1', 0), Fixture) as http:
        threading.Thread(target=http.serve_forever, daemon=True).start()
        env = {k: v for k, v in os.environ.items() if not k.startswith('PLAAGENT_')}
        env.update(HOME=home, PLAAGENT_HOME=home + '/state', PLAAGENT_CPP_API=api,
                   PLAAGENT_CPP_URL=f'http://127.0.0.1:{http.server_port}/v1/{api}',
                   PLAAGENT_CPP_MODEL='fixture', PLAAGENT_CPP_API_KEY='fixture')
        with subprocess.Popen([core, 'app-server', '--listen', 'stdio://', '--desktop'],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env, cwd=home, text=True) as proc:
            def send(method, **params):
                print(json.dumps(dict(id=1, method=method, params=params)), file=proc.stdin, flush=True)

            def rpc(method, **params):
                send(method, **params)
                for line in proc.stdout:
                    packet = json.loads(line)
                    if packet.get('id') == 1:
                        return packet['result']
                raise AssertionError(method)

            rpc('initialize')
            tid = rpc('thread/start', cwd=home)['thread']['id']
            turn = rpc('turn/start', threadId=tid, interactive=True, input=[dict(type='text', text='test')])['turn']['id']
            for line in proc.stdout:
                event = json.loads(line)
                method, p = event.get('method'), event.get('params', {})
                if method == 'turn/modelProgress' and '秒后重试' in p['label']:
                    notices.append(p['label'])
                    if scenario == 'cancel':
                        send('turn/interrupt', threadId=tid, turnId=turn)
                assert not method or not method.endswith('requestApproval'), event
                if method == 'item/agentMessage/delta':
                    chunks.append(p['delta'])
                if method == 'turn/completed':
                    result = p['turn']
                    assert result['status'] == expected, result
                    if expected == 'completed':
                        text = '旧答案全文' if scenario == 'partial' else '新答案'
                        assert result['items'][-1]['text'] == text, result
                        if scenario == 'partial':
                            assert ''.join(chunks) == text, chunks
                    if scenario == 'cancel':
                        time.sleep(1.3)
                    break
            else:
                raise AssertionError('missing turn/completed')
        http.shutdown()
    assert len(bodies) == attempts and len(set(bodies)) == 1, times
    assert len(notices) == (1 if scenario == 'cancel' else attempts - 1), notices
    if scenario == 'timeout':
        assert 60 <= times[1] - times[0] < 66 and '60 秒' in notices[0], notices
    print(api, scenario, 'OK', flush=True)


if '--slow' in sys.argv:
    check('responses', 'timeout', 2, 'completed')
for protocol in ('chat', 'responses'):
    check(protocol, 'partial', 2, 'completed')
check('responses', 'changed', 2, 'completed')
check('chat', 'tool-cut', 2, 'completed')
check('chat', 'disconnect', 2, 'completed')
check('responses', 'cancel', 1, 'interrupted')
check('chat', 'exhaust', 5, 'failed')
