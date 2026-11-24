import { InstanceBase, InstanceStatus, runEntrypoint } from '@companion-module/base'
import { createState, applyMessage, setConnected, refreshTimeVars, buildCommand, TIME_VARS } from './model.js'
import { getActions } from './actions.js'
import { getFeedbacks, TIME_FEEDBACKS } from './feedbacks.js'
import { getPresets } from './presets.js'
import { variableDefinitions } from './variables.js'

const BACKOFF_MS = [1000, 2000, 4000, 8000, 10000] // 1 s -> 10 s
const TICK_MS = 100 // variaveis de tempo a 10 Hz, interpoladas localmente
const MAX_MESSAGE_CHARS = 1_000_000

class SmartPlayerInstance extends InstanceBase {
	constructor(internal) {
		super(internal)
		this.model = createState()
		this.ws = null
		this.attempt = 0
		this.reconnectTimer = null
		this.tickTimer = null
		this.destroyed = false
		this.seq = 0
		this.cuesKey = ''
		this.lastVars = {}
	}

	async init(config) {
		this.config = config || {}
		this.destroyed = false
		this.setActionDefinitions(getActions(this))
		this.setFeedbackDefinitions(getFeedbacks(this))
		this.setVariableDefinitions(variableDefinitions)
		this.setPresetDefinitions(getPresets(this.model.cues))
		this.pushVariables(true)
		this.tickTimer = setInterval(() => this.tick(), TICK_MS)
		this.connect()
	}

	async destroy() {
		this.destroyed = true
		clearInterval(this.tickTimer)
		clearTimeout(this.reconnectTimer)
		this.closeSocket()
	}

	async configUpdated(config) {
		this.config = config || {}
		this.attempt = 0
		this.reconnectNow()
	}

	getConfigFields() {
		return [
			{ type: 'textinput', id: 'host', label: 'IP ou nome do PC do Smart Player', width: 8, default: '127.0.0.1' },
			{ type: 'number', id: 'port', label: 'Porta da API', width: 4, min: 1024, max: 65535, default: 8088 },
			{
				type: 'textinput',
				id: 'token',
				label: 'Token (vazio se a API nao tiver token)',
				width: 12,
				default: '',
			},
		]
	}

	// ---- Ligacao

	url() {
		const host = String(this.config.host || '127.0.0.1').trim()
		const port = Number.parseInt(String(this.config.port ?? 8088), 10)
		if (!host || !/^[A-Za-z0-9.\-:_]+$/.test(host) || !Number.isInteger(port) || port < 1 || port > 65535) return null
		const token = String(this.config.token || '').trim()
		const h = host.includes(':') ? `[${host}]` : host
		return `ws://${h}:${port}/api/v1/ws${token ? `?token=${encodeURIComponent(token)}` : ''}`
	}

	closeSocket() {
		const ws = this.ws
		this.ws = null
		if (!ws) return
		ws.onopen = ws.onmessage = ws.onerror = ws.onclose = null
		try {
			ws.close()
		} catch {
			/* ja fechado */
		}
	}

	reconnectNow() {
		clearTimeout(this.reconnectTimer)
		this.closeSocket()
		this.connect()
	}

	connect() {
		if (this.destroyed) return
		const url = this.url()
		if (!url) {
			this.updateStatus(InstanceStatus.BadConfig, 'IP/porta invalidos')
			return
		}
		this.updateStatus(InstanceStatus.Connecting)
		let ws
		try {
			ws = new WebSocket(url)
		} catch (e) {
			this.onLost(`Nao foi possivel abrir a ligacao: ${e.message}`)
			return
		}
		this.ws = ws
		ws.onopen = () => {
			if (this.ws !== ws) return
			this.attempt = 0
			this.updateStatus(InstanceStatus.Ok)
			this.log('info', 'Ligado ao motor do Smart Player')
		}
		ws.onmessage = (ev) => {
			if (this.ws === ws) this.onMessage(ev.data)
		}
		ws.onerror = () => {} // o detalhe chega no onclose
		ws.onclose = () => {
			if (this.ws !== ws) return
			this.ws = null
			this.onLost('Sem ligacao ao motor (confirma o IP, a porta e o token; a API tem de estar ligada nas Preferencias > Rede)')
		}
	}

	onLost(message) {
		if (this.destroyed) return
		setConnected(this.model, false)
		this.pushVariables(false)
		this.checkFeedbacks()
		this.updateStatus(InstanceStatus.ConnectionFailure, message)
		const delay = BACKOFF_MS[Math.min(this.attempt, BACKOFF_MS.length - 1)]
		this.attempt++
		clearTimeout(this.reconnectTimer)
		this.reconnectTimer = setTimeout(() => this.connect(), delay)
	}

	onMessage(data) {
		if (typeof data !== 'string' || data.length > MAX_MESSAGE_CHARS) return
		let msg
		try {
			msg = JSON.parse(data)
		} catch {
			return
		}
		if (msg && msg.type === 'reply') {
			if (msg.ok === false) this.log('warn', `O motor recusou o comando: ${String(msg.error ?? 'erro desconhecido')}`)
			return
		}
		if (!applyMessage(this.model, msg, Date.now())) return
		if (msg.type === 'playlist') this.onPlaylist()
		this.pushVariables(false)
		this.checkFeedbacks()
	}

	onPlaylist() {
		// A lista de cues das acoes e os presets so se refazem quando a playlist muda.
		const key = JSON.stringify(this.model.cues.map((q) => [q.index, q.id, q.label, q.name]))
		if (key === this.cuesKey) return
		this.cuesKey = key
		this.setActionDefinitions(getActions(this))
		this.setPresetDefinitions(getPresets(this.model.cues))
	}

	// ---- Variaveis e relogio local

	pushVariables(force) {
		const changed = {}
		for (const [k, v] of Object.entries(this.model.vars)) {
			if (force || this.lastVars[k] !== v) changed[k] = v
		}
		if (Object.keys(changed).length === 0) return
		Object.assign(this.lastVars, changed)
		this.setVariableValues(changed)
	}

	tick() {
		const playing = this.model.connected && this.model.cue.state === 'playing'
		if (!playing) return
		refreshTimeVars(this.model, Date.now())
		const before = TIME_VARS.map((k) => this.lastVars[k]).join('|')
		this.pushVariables(false)
		if (TIME_VARS.map((k) => this.lastVars[k]).join('|') !== before) this.checkFeedbacks(...TIME_FEEDBACKS)
	}

	// ---- Comandos

	send(name, args = {}) {
		const ws = this.ws
		if (!ws || ws.readyState !== 1) {
			this.log('warn', `Sem ligacao ao motor: comando "${name}" ignorado`)
			return
		}
		try {
			ws.send(buildCommand(name, args, ++this.seq))
		} catch (e) {
			this.log('warn', `Falhou o envio de "${name}": ${e.message}`)
		}
	}
}

runEntrypoint(SmartPlayerInstance, [])
