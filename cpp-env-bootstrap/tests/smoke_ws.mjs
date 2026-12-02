// WebSocket 端到端冒烟：启动 C++ echo/rpc 服务器，用 Node 内置 WebSocket 客户端
// 验证 ping->pong 与 shutdown->进程退出码 0。用法：node smoke_ws.mjs <path-to-ws_echo_server>
import { spawn } from 'node:child_process';
import process from 'node:process';

const serverPath = process.argv[2];
const PORT = 18923;

function fail(msg) {
  console.error('SMOKE FAIL:', msg);
  process.exit(1);
}

if (!serverPath) fail('missing server path');

const server = spawn(serverPath, [], { stdio: ['ignore', 'pipe', 'pipe'] });
let exited = false;
let exitCode = null;
server.on('exit', (code) => { exited = true; exitCode = code; });
server.stderr.on('data', (d) => console.error('server stderr:', d.toString().trim()));

// 1) 等服务器 READY
await new Promise((resolve, reject) => {
  const to = setTimeout(() => reject(new Error('READY timeout')), 10000);
  server.stdout.on('data', (d) => {
    if (d.toString().includes('READY')) { clearTimeout(to); resolve(); }
  });
  server.on('exit', (c) => { clearTimeout(to); reject(new Error('server exited early: ' + c)); });
}).catch((e) => { server.kill(); fail(e.message); });

// 2) 连接 + ping->pong + shutdown
const ws = new WebSocket(`ws://127.0.0.1:${PORT}`);
let gotPong = false;
await new Promise((resolve, reject) => {
  const to = setTimeout(() => reject(new Error('ws interaction timeout')), 10000);
  ws.onopen = () => ws.send(JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'ping' }));
  ws.onmessage = (ev) => {
    const msg = JSON.parse(ev.data);
    if (msg.result === 'pong' && !gotPong) {
      gotPong = true;
      ws.send(JSON.stringify({ jsonrpc: '2.0', id: 2, method: 'shutdown' }));
    } else if (msg.result === 'bye') {
      clearTimeout(to);
      resolve();
    }
  };
  ws.onerror = () => { clearTimeout(to); reject(new Error('ws error')); };
}).catch((e) => { try { ws.close(); } catch {} server.kill(); fail(e.message); });

try { ws.close(); } catch {}

// 3) 等服务器以 0 退出
const code = await new Promise((resolve) => {
  if (exited) return resolve(exitCode);
  const to = setTimeout(() => resolve(-1), 5000);
  server.on('exit', (c) => { clearTimeout(to); resolve(c); });
});
if (code !== 0) fail('server exit code = ' + code);

console.log('SMOKE PASS: ping->pong, shutdown->exit 0');
process.exit(0);
