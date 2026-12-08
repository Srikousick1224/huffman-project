const { spawn } = require('node:child_process');
const crypto = require('node:crypto');
const fs = require('node:fs');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');

const PROJECT_ROOT = path.resolve(__dirname, '..');
const MAX_BYTES = 4 * 1024 * 1024;
const MAX_RESPONSE_BYTES = 4.5 * 1024 * 1024;

function json(res, status, value) {
  res.statusCode = status;
  res.setHeader('Content-Type', 'application/json; charset=utf-8');
  res.setHeader('Cache-Control', 'no-store');
  res.end(JSON.stringify(value));
}

async function readBody(req) {
  const chunks = [];
  let size = 0;
  for await (const chunk of req) {
    size += chunk.length;
    if (size > MAX_BYTES) {
      const error = new Error('Vercel demo limit is 4 MB per request.');
      error.statusCode = 413;
      throw error;
    }
    chunks.push(chunk);
  }
  return Buffer.concat(chunks, size);
}

function requestServer(port, method, requestPath, body, contentType) {
  return new Promise((resolve, reject) => {
    const headers = { 'Content-Length': String(body.length) };
    if (contentType) headers['Content-Type'] = contentType;
    const request = http.request({
      hostname: '127.0.0.1',
      port,
      method,
      path: requestPath,
      headers,
      timeout: 25000
    }, response => {
      const chunks = [];
      let size = 0;
      response.on('data', chunk => {
        size += chunk.length;
        if (size > MAX_RESPONSE_BYTES) {
          response.destroy(new Error('Vercel response limit exceeded.'));
          return;
        }
        chunks.push(chunk);
      });
      response.on('end', () => resolve({
        statusCode: response.statusCode || 502,
        headers: response.headers,
        body: Buffer.concat(chunks, size)
      }));
      response.on('error', reject);
    });
    request.on('timeout', () => request.destroy(new Error('C++ server request timed out.')));
    request.on('error', reject);
    request.end(body);
  });
}

function pause(ms) {
  return new Promise(resolve => setTimeout(resolve, ms));
}

async function startServer() {
  const source = path.join(PROJECT_ROOT, 'build-linux', 'huffman_server');
  if (!fs.existsSync(source)) throw new Error('The bundled Linux C++ server is missing.');

  const executable = path.join(os.tmpdir(), `huffman-server-${process.pid}-${crypto.randomBytes(6).toString('hex')}`);
  fs.copyFileSync(source, executable);
  fs.chmodSync(executable, 0o755);

  let lastError = '';
  for (let attempt = 0; attempt < 5; attempt++) {
    const port = crypto.randomInt(20000, 60000);
    const child = spawn(executable, [
      '--port', String(port),
      '--host', '127.0.0.1',
      '--web', path.join(PROJECT_ROOT, 'web'),
      '--results', path.join(PROJECT_ROOT, 'benchmarks', 'results', 'results.json'),
      '--max-upload-mb', '4'
    ], { stdio: ['ignore', 'ignore', 'pipe'] });

    let stderr = '';
    child.stderr.on('data', chunk => { stderr = (stderr + chunk.toString()).slice(-4000); });
    let childError = null;
    child.on('error', error => { childError = error; });

    try {
      const deadline = Date.now() + 5000;
      let ready = false;
      while (Date.now() < deadline) {
        if (childError) throw childError;
        if (child.exitCode !== null) throw new Error(stderr || `C++ server exited (${child.exitCode}).`);
        try {
          const health = await requestServer(port, 'GET', '/api/health', Buffer.alloc(0));
          if (health.statusCode === 200) { ready = true; break; }
        } catch (_) {}
        await pause(80);
      }
      if (!ready) throw new Error(stderr || 'C++ server did not start in time.');

      let stopped = false;
      const stop = () => new Promise(resolve => {
        if (stopped) return resolve();
        stopped = true;
        if (child.exitCode !== null || child.signalCode !== null) return resolve();
        const force = setTimeout(() => child.kill('SIGKILL'), 500);
        force.unref();
        child.once('exit', () => { clearTimeout(force); resolve(); });
        child.kill('SIGTERM');
      });
      return { port, stop, executable };
    } catch (error) {
      lastError = error.message || String(error);
      child.kill('SIGTERM');
      await pause(50);
      if (attempt === 4) break;
    }
  }
  try { fs.unlinkSync(executable); } catch (_) {}
  throw new Error(lastError || 'Could not start the C++ server.');
}

function sendUpstream(res, result) {
  res.statusCode = result.statusCode;
  for (const key of ['content-type', 'content-disposition', 'cache-control']) {
    if (result.headers[key]) res.setHeader(key, result.headers[key]);
  }
  res.end(result.body);
}

function rejectLargeDecompression(requestPath, body, res) {
  if (!['/api/decompress', '/api/decompress/download'].includes(requestPath)) return false;
  if (body.length < 14 || body.toString('ascii', 0, 4) !== 'HUF1') return false;
  const restoredSize = body.readBigUInt64LE(6);
  if (restoredSize <= BigInt(MAX_BYTES)) return false;
  json(res, 413, { ok: false, error: 'Vercel demo limit is 4 MB for restored files.' });
  return true;
}

module.exports = async function handler(req, res) {
  let body;
  try {
    body = await readBody(req);
  } catch (error) {
    return json(res, error.statusCode || 400, { ok: false, error: error.message || 'Invalid request body.' });
  }

  let requestPath;
  try {
    requestPath = new URL(req.url || '/', 'http://vercel.local').pathname;
  } catch (_) {
    return json(res, 400, { ok: false, error: 'Invalid request URL.' });
  }
  if (rejectLargeDecompression(requestPath, body, res)) return;

  let worker;
  try {
    worker = await startServer();
    const url = new URL(req.url || '/', 'http://vercel.local');
    const directDownload = /^\/api\/(compress|decompress)\/download$/.exec(url.pathname);
    if (directDownload && req.method !== 'POST') return json(res, 405, { ok: false, error: 'Use POST.' });
    let result;
    if (directDownload) {
      const operation = directDownload[1];
      const metadata = await requestServer(
        worker.port,
        'POST',
        `/api/${operation}${url.search}`,
        body,
        req.headers['content-type']
      );
      if (metadata.statusCode !== 200) {
        result = metadata;
      } else {
        let value;
        try { value = JSON.parse(metadata.body.toString('utf8')); }
        catch (_) { throw new Error('C++ server returned invalid operation metadata.'); }
        if (!value.id) throw new Error('C++ server did not return a download id.');
        result = await requestServer(
          worker.port,
          'GET',
          `/api/download/${encodeURIComponent(value.id)}`,
          Buffer.alloc(0)
        );
      }
    } else {
      result = await requestServer(
        worker.port,
        req.method || 'GET',
        req.url || '/',
        body,
        req.headers['content-type']
      );
    }
    sendUpstream(res, result);
  } catch (error) {
    if (!res.headersSent) json(res, 502, { ok: false, error: error.message || 'C++ server unavailable.' });
    else res.end();
  } finally {
    if (worker) await worker.stop();
    if (worker) { try { fs.unlinkSync(worker.executable); } catch (_) {} }
  }
};

module.exports.config = { api: { bodyParser: false } };
