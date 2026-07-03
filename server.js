// server.js
const express  = require('express');
const http     = require('http');
const { Server } = require('socket.io');
const mqtt     = require('mqtt');
const cors     = require('cors');
const path     = require('path');

const app    = express();
const server = http.createServer(app);
const io     = new Server(server, { cors: { origin: '*' } });

app.use(cors());
app.use(express.static(path.join(__dirname, 'public')));

// ── Historial en memoria (últimas 200 muestras) ──────────
const MAX_HISTORY = 200;
let history = [];
let stats   = { presence: false, motion: false, lastSeen: null };

// ── Conectar al broker MQTT local ────────────────────────
const mqttClient = mqtt.connect('mqtt://localhost:1883');

mqttClient.on('connect', () => {
  console.log('✅ Conectado al broker MQTT');
  mqttClient.subscribe('csi/data');
  mqttClient.subscribe('csi/#');  // todos los subtopics
});

mqttClient.on('message', (topic, message) => {
  try {
    const data = JSON.parse(message.toString());
    const entry = {
      ...data,
      serverTs: Date.now()
    };

    // Guardar en historial
    history.push(entry);
    if (history.length > MAX_HISTORY) history.shift();

    // Actualizar estado global
    stats.presence = data.presence;
    stats.motion   = data.motion;
    stats.lastSeen = new Date().toISOString();

    // Emitir en tiempo real a todos los clientes web
    io.emit('csi-data', entry);
    io.emit('stats', stats);

    console.log(`📡 [${data.device}] Power:${data.meanPower?.toFixed(1)} Var:${data.variance?.toFixed(1)} | Presencia:${data.presence} Mov:${data.motion}`);
  } catch (e) {
    console.error('Error parsing MQTT message:', e.message);
  }
});

// ── REST API ─────────────────────────────────────────────
app.get('/api/history', (req, res) => {
  const limit = parseInt(req.query.limit) || 50;
  res.json(history.slice(-limit));
});

app.get('/api/stats', (req, res) => {
  res.json(stats);
});

app.get('/api/health', (req, res) => {
  res.json({ ok: true, ts: Date.now(), historySize: history.length });
});

// ── Socket.io ────────────────────────────────────────────
io.on('connection', (socket) => {
  console.log('🖥️  Cliente web conectado:', socket.id);
  // Enviar historial al conectarse
  socket.emit('history', history.slice(-50));
  socket.emit('stats', stats);
});

server.listen(3003, () => {
  console.log('🚀 Servidor corriendo en http://0.0.0.0:3003');
});