"""Loopback-only API fixtures. Never read real keys, boards or network endpoints."""
import base64
import json
import subprocess
import threading
import time
import traceback
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import pymupdf

seen = []
errors = []

def check_png(encoded):
    raw = base64.b64decode(encoded, validate=True)
    pix = pymupdf.Pixmap(raw)
    assert (pix.width, pix.height) == (800, 400), (pix.width, pix.height)
    assert pix.pixel(320, 100)[:3] == (0, 0, 0)
    assert pix.pixel(320, 200)[:3] == (255, 255, 255)
    assert pix.pixel(320, 300)[:3] == (255, 255, 255)
    assert pix.pixel(0, 0)[:3] == (255, 255, 255)
    Path("public.png").write_bytes(raw)

class Mock(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        try:
            self.respond()
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass
        except Exception:
            errors.append(traceback.format_exc())
            self.send_error(400)

    def respond(self):
        data = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        path = self.path
        if path.startswith('/edge/'):
            fixture = {
                'nulls': [{"choices":[{"delta":{"content":"ok"}}]}, {"choices":[{"delta":None}]},
                          {"choices":[None]}, {"output":[None,{"content":None},{"content":[None,{"text":"!"}]}]},
                          {"candidates":[{"content":{"parts":123}}]}, {"content":[{"thought":None,"text":"."}]},
                          {"type":"content_block_delta","delta":None}],
                'max': [{"candidates":[{"content":{"parts":[{"text":"ok"}]},"finishReason":"MAX_TOKENS"}]}],
                'safety': [{"candidates":[{"content":None,"finishReason":"SAFETY"}]}]
            }[path.split('/')[2]]
            self.send_response(200)
            self.send_header("Content-Type","text/event-stream")
            self.end_headers()
            for frame in fixture:
                self.wfile.write(('data: '+json.dumps(frame)+'\n\n').encode())
            return
        if path == '/blocked':
            raise AssertionError('Followed a redirect')
        if path.startswith('/redirect'):
            self.send_response(307)
            self.send_header("Location", f"http://127.0.0.1:{self.server.server_port}/blocked")
            self.end_headers()
            return
        if path.startswith('/diagnostic'):
            self.send_response(400 if '/http/' in path else 200)
            self.send_header("Content-Type","application/json")
            self.end_headers()
            self.wfile.write(b'{"error":{"message":"unsupported reasoning_effort, secret-test-key private-input"}}')
            return
        if path.startswith('/invalid'):
            self.send_error(401, 'secret-test-key')
            return
        if path.startswith('/slow'):
            Path("started").touch()
            time.sleep(3)
            return
        key = 'secret-test-key'
        gem = '/models/' in path
        chat = path.endswith('/chat/completions')
        resp = path.endswith('/responses')
        claude = path.endswith('/messages')
        assert gem or chat or claude or resp, path
        if gem:
            assert self.headers['x-goog-api-key'] == key
            assert '/models/mock-vision:' in path
            assert data['systemInstruction']['parts'][0]['text']
            turns = data['contents']
            encoded = turns[0]['parts'][0]['inlineData']['data']
            stream = 'alt=sse' in path
        else:
            assert data['model'] == 'mock-vision'
            stream = data['stream']
            turns = data['input' if resp else 'messages']
            if claude:
                assert self.headers['x-api-key'] == key and self.headers['anthropic-version'] == '2023-06-01'
                assert data['max_tokens'] > 0 and data['system']
                encoded = turns[0]['content'][0]['source']['data']
            else:
                assert self.headers['Authorization'] == 'Bearer ' + key
                if chat:
                    assert turns[0]['role'] == 'system'
                    turns = turns[1:]
                else:
                    assert data['store'] is False and data['instructions']
                if path == '/ui/chat/completions' and '公开画板上书写' in data['messages'][0]['content']:
                    assert len(turns)==1
                    q = turns[0]['content'][1]['text']
                    encoded = turns[0]['content'][0]['image_url']['url'].split(',')[1]
                    raw = base64.b64decode(encoded)
                    pix = pymupdf.Pixmap(raw)
                    assert pix.width>=1000
                    if '延迟写入' in q:
                        time.sleep(.7)
                    if '限定测试' in q:
                        assert 'allowedBox' in q and pix.width==1800 and pix.height==600
                        assert pix.pixel(200,100)[:3]==(0,0,0) and pix.pixel(600,100)[:3]==(255,255,255)
                        if '第 1 轮' in q:
                            out={'action':'ink','answers':[dict(box=[30,40,230,280],text="A")]}
                        elif '第 2 轮' in q:
                            assert '操作未执行' in q
                            out={'action':'ink','answers':[dict(box=[650,130,900,490],text="x^2",formula=True)]}
                        else:
                            out={'action':'finish'}
                    elif '第 1 轮' in q:
                        Path('writer-before.png').write_bytes(raw)
                        out = {'action':'ink','answers':[
                            {'text':'解：f(x) = x² − 4x + 5\n        = (x − 2)² + 1\n当 x = 2 时，最小值为 1。','box':[495,130,965,490]},
                            {'text':r'∫_{0}^{1} \frac{x}{\sqrt{1+x^{2}}} dx = √2 − 1','formula':True,'box':[480,720,970,955]},
                            {'text':'最大值为 5。','box':[495,540,825,665],'color':'red'}],
                            'paths':[{'points':[[495,680],[670,685,.7],[807,680]],'color':'red'}]}
                    else:
                        assert '第 2 轮' in q and 'applied' in q and raw!=Path('writer-before.png').read_bytes()
                        Path('writer-after.png').write_bytes(raw)
                        out = {'action':'finish'}
                    self.send_response(200)
                    self.send_header('Content-Type','text/event-stream')
                    self.end_headers()
                    self.wfile.write(('data: '+json.dumps({'choices':[{'delta':{'content':json.dumps(out)}}]})+'\n\ndata: [DONE]\n\n').encode())
                    return
                if path == '/ui/chat/completions' and isinstance(turns[-1]['content'], str) and turns[-1]['content'] in ('出一道求最值的题', '钢笔改紫色，宽度 4.5，开启参考线，框题备用键 F15'):
                    assert len(turns) == 1 and turns[0]['role']=='user'
                    assert 'image_url' not in str(data) and '初中几何' not in str(data)
                    system = data['messages'][0]['content']
                    if turns[0]['content'].startswith('出'):
                        assert '题卡' in system
                        text = '已知函数 f(x) = x² − 4x + 5，x ∈ [0, 3]。\n（1）写出该函数的对称轴。\n（2）求函数在给定区间内的最大值和最小值。'
                    else:
                        assert '直线工具' in system
                        text = json.dumps(dict(color='紫笔',pen='钢笔',width=4.5,guide=True,shortcuts={'AI 框选解题':['Q','F15']}),ensure_ascii=False)
                    self.send_response(200)
                    self.send_header('Content-Type','text/event-stream')
                    self.end_headers()
                    self.wfile.write(('data: '+json.dumps({'choices':[{'delta':{'content':text}}]})+'\n\ndata: [DONE]\n\n').encode())
                    return
                if path.startswith('/text/'):
                    assert turns == [{'role':'user','content':'画图'}]
                    self.send_response(200)
                    self.end_headers()
                    self.wfile.write(b'{"error":null,"choices":[{"message":{"content":"Text OK"}}]}')
                    return
                url = turns[0]['content'][0]['image_url']
                url = url if resp else url['url']
                assert url.startswith('data:image/png;base64,')
                encoded = url.split(',')[1]
        assert turns[0]['role'] == 'user'
        check_png(encoded)
        if len(turns) > 1:
            assert len(turns)==3 and turns[1]['role'] == ('model' if gem else 'assistant')
            assert '核对' in str(turns[2]) and '答案' in str(turns[1])
        seen.append((path, stream, len(turns)))
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream' if stream else 'application/json')
        self.end_headers()
        def chunk(text):
            if gem:
                return {"candidates":[{"content":{"parts":[{"text":text}]}}]}
            if chat:
                return {"choices":[{"delta" if stream else "message":{"content":text}}]}
            if resp:
                return {"type":"response.output_text.delta","delta":text} if stream else {"output":[{"content":[{"type":"output_text","text":text}]}]}
            return {"type":"content_block_delta","delta":{"type":"text_delta","text":text}} if stream else {"content":[{"type":"text","text":text}]}
        if not stream:
            self.wfile.write(json.dumps(chunk("答案")).encode())
            return
        if chat:
            self.wfile.write(b'data: {"choices":[{"delta":{"content":null,"reasoning_content":"internal"},"finish_reason":null}]}\n\n')
        words=['答','案',r' \(\frac{1}{2}\) <i>示例</i>']
        if path.startswith('/ui/') and len(turns)==1:
            words.append('\n```inkplot\n' + '{"title":"积分区域 D","x":[-0.15,1.15],"y":[-0.15,1.15],"regions":[{"var":"x","range":[0,1],"low":"x^2","high":"x"}],"curves":[{"var":"x","range":[0,1.05],"expr":"x^2"},{"var":"x","range":[0,1.05],"expr":"x"}],"points":[[0,0,"O"],[1,1,"A"]]}' + '\n```')
        for word in words:
            raw = ('data: '+json.dumps(chunk(word), ensure_ascii=False)+'\r\n\r\n').encode()
            i = raw.index(word.encode()) + 1 if len(word)==1 else len(raw)//2
            self.wfile.write(raw[:i])
            time.sleep(.02)
            self.wfile.write(raw[i:])
            time.sleep(.08)
        end = '[DONE]' if chat else '{"type":"response.completed"}' if resp else '{"type":"message_stop"}' if claude else ''
        if end:
            self.wfile.write(('data: '+end+'\n\n').encode())

def bridge(proc):
    import sys
    for _ in range(1400):
        if proc.poll() is not None:
            return
        if Path("mcp.start").exists() and Path("mcp.start").read_text().strip():
            break
        time.sleep(.05)
    assert int(Path("mcp.start").read_text())==proc.pid
    script = Path(__file__).resolve().parents[1] / "inkstudio_mcp.py"
    with subprocess.Popen([sys.executable,'-I',str(script),'--pid',str(proc.pid)], stdin=subprocess.PIPE,stdout=subprocess.PIPE) as mcp:
        def rpc(method, **params):
            mcp.stdin.write(json.dumps(dict(id=1,jsonrpc="2.0",method=method,params=params)).encode()+b'\n')
            mcp.stdin.flush()
            return json.loads(mcp.stdout.readline())['result']
        def call(name, **args):
            result=rpc('tools/call',name=name,arguments=args)
            assert not result.get('isError'),result
            row=result['content']
            return json.loads(row[0]['text']),base64.b64decode(row[1]['data']) if len(row)>1 else None
        assert 'tools' in rpc('initialize')['capabilities']
        assert len(rpc('tools/list')['tools'])>=9
        mcp.stdin.write(b'\n  \n{"jsonrpc":"2.0","method":"ping","id":2,"params":null}\n')
        mcp.stdin.flush()
        assert json.loads(mcp.stdout.readline())['result']=={}
        assert rpc('tools/call',name='get_settings',arguments=None)['content']
        settings=call('get_settings')[0]
        assert settings['shortcuts']['AI 框选解题']==['Q','F7']
        state,orig=call('inspect_board')
        request=dict(view=state['view'],answers=[dict(text="x = 3",box=[600,200,850,350])])
        cli=[sys.executable,'-I',str(script),'--pid',str(proc.pid),'--send','command.json']
        target=Path("mcp-conflict.png")
        target.write_bytes(b"do not overwrite")
        for name,dest in [('write_board','no-write.png'),('write_board',str(target)),('inspect_board',str(target))]:
            Path("command.json").write_text(json.dumps(dict(name=name,arguments=request if name=='write_board' else {})),encoding='utf-8')
            error=subprocess.run([*cli,'--png',dest],capture_output=True,timeout=5)
            assert error.returncode==2 and b'--png requires' in error.stderr
        assert target.read_bytes()==b'do not overwrite' and not Path('no-write.png').exists()
        Path("command.json").write_text('{"name":"get_settings","arguments":null}',encoding='utf-8')
        got=subprocess.run(cli,capture_output=True,timeout=5,check=True)
        assert json.loads(got.stdout.decode('utf-8'))==settings
        print('[PASS] MCP CLI UTF-8 and --png rejection before write or overwrite')
        meta,preview=call('preview_board',**request)
        assert meta['status']=='preview_only' and orig!=preview and 570<meta['left']<800
        assert call('write_board',**request)[0]['status']=='applied'
        assert rpc('tools/call',name='write_board',arguments=request)['isError']
        state,after=call('inspect_board')
        assert pymupdf.Pixmap(after).samples==pymupdf.Pixmap(preview).samples
        call('undo_board',view=state['view'])
        assert call('inspect_board')[1]==orig
        call('finish_board')
        assert rpc('tools/call',name='inspect_board',arguments={})['isError']
        mcp.stdin.close()
        assert mcp.wait(timeout=4)==0
    Path('mcp.done').touch()

if __name__ == '__main__':
    Path('plot_cases.json').write_bytes(Path(__file__).with_name('plot_cases.json').read_bytes())
    with ThreadingHTTPServer(('127.0.0.1', 0), Mock) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        with subprocess.Popen([str(Path('InkStudio.exe').resolve()), str(server.server_port)]) as proc:
            try:
                bridge(proc)
                proc.wait(timeout=90)
            finally:
                if proc.poll() is None:
                    proc.terminate()
        server.shutdown()
        for error in errors:
            print(error)
        print('Verified loopback requests:', seen)
        assert not proc.returncode and not errors
        assert sum(path.startswith('/ui/') for path, _, _ in seen)==2
        assert len(seen)==10, seen
        # At 150% DPI the gesture mask has a straight top edge at y=244.5.
        # Require actual dash gaps and the same translucent fill while awaiting lift.
        for name in ('hint-swipe.png', 'hint-lift.png'):
            frame=pymupdf.Pixmap(name)
            assert frame.width==1000 and frame.height==750
            edge=[frame.pixel(x,244)[0]<200 for x in range(266,584)]
            assert sum(a!=b for a,b in zip(edge, edge[1:]))>=24, name
            r,g,b=frame.pixel(310,345)[:3]
            assert 230<g<244 and 3<=r-g<=8 and b>=249, name
        print('[PASS] Dashed lavender gesture mask in swipe and tip-lift frames')
        graph=pymupdf.Pixmap("integral.png")
        assert graph.width==1280
        # The point (0.5, 0.375) is between the two bounds. (0.53, 0.1) is not.
        r,g,b=graph.pixel(678,600)[:3]
        assert g-r>25 and graph.pixel(695,764)[:3]==(255,255,255)
        print('[PASS] integration region filled only between y=x^2 and y=x')
        print('[PASS] exact request count and all uploaded pixels, formats, headers and history verified')
