// Modelo puro do modulo (sem Companion, sem rede): estado do motor, variaveis e comandos.
// Tudo o que vem do motor e tratado como dados nao fiaveis: tipos errados sao ignorados.

const isObj = (v) => v !== null && typeof v === 'object' && !Array.isArray(v)
const num = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : 0)
const str = (v) => (typeof v === 'string' ? v : '')
const bool = (v) => v === true

/** mm:ss arredondado para cima; h:mm:ss a partir de 1 hora; negativos e invalidos dao 00:00. */
export function formatTime(seconds) {
	if (typeof seconds !== 'number' || !Number.isFinite(seconds) || seconds <= 0) return '00:00'
	const t = Math.ceil(seconds)
	const h = Math.floor(t / 3600)
	const m = Math.floor((t % 3600) / 60)
	const s = t % 60
	const two = (n) => String(n).padStart(2, '0')
	return h > 0 ? `${h}:${two(m)}:${two(s)}` : `${two(m)}:${two(s)}`
}

const TIME_VARS = ['time_remaining', 'time_remaining_s', 'time_elapsed', 'time_duration']

function emptyVars() {
	return {
		time_remaining: '00:00',
		time_remaining_s: '0',
		time_elapsed: '00:00',
		time_duration: '00:00',
		cue_id: '',
		cue_label: '',
		cue_name: '',
		next_cue_name: '',
		state: '',
		show_mode: '0',
		awaiting_go: '0',
		project: '',
		connected: '0',
	}
}

export function createState() {
	return {
		connected: false,
		project: '',
		cues: [], // {index,id,label,name,duration,loops}
		engine: { showMode: false, testCard: false, awaitingGo: false },
		cue: { index: -1, id: '', label: '', name: '', state: '', elapsed: 0, remaining: 0, duration: 0, infinite: false, next: null },
		receivedAtMs: 0,
		vars: emptyVars(),
	}
}

function dtSeconds(state, nowMs) {
	return Math.max(0, (nowMs - state.receivedAtMs) / 1000)
}

/** Tempo restante interpolado localmente: so desce a tocar e nunca fica negativo. */
export function interpolatedRemaining(state, nowMs) {
	const c = state.cue
	if (c.state !== 'playing') return Math.max(0, c.remaining)
	return Math.max(0, c.remaining - dtSeconds(state, nowMs))
}

/** Tempo decorrido interpolado: so sobe a tocar e nao passa da duracao da passagem. */
export function interpolatedElapsed(state, nowMs) {
	const c = state.cue
	if (c.state !== 'playing') return c.elapsed
	const e = c.elapsed + dtSeconds(state, nowMs)
	return c.duration > 0 && !c.infinite ? Math.min(e, c.duration) : e
}

/** Atualiza so as variaveis de tempo (10 Hz) a partir do relogio local. */
export function refreshTimeVars(state, nowMs) {
	const c = state.cue
	const rem = interpolatedRemaining(state, nowMs)
	state.vars.time_remaining = c.infinite ? '--:--' : formatTime(rem)
	state.vars.time_remaining_s = String(Math.round(rem * 10) / 10)
	state.vars.time_elapsed = formatTime(interpolatedElapsed(state, nowMs))
	state.vars.time_duration = formatTime(c.duration)
}

function refreshAllVars(state, nowMs) {
	const c = state.cue
	const v = state.vars
	v.cue_id = c.id
	v.cue_label = c.label
	v.cue_name = c.name
	v.next_cue_name = c.next ? c.next.name : ''
	v.state = c.state
	v.show_mode = state.engine.showMode ? '1' : '0'
	v.awaiting_go = state.engine.awaitingGo ? '1' : '0'
	v.project = state.project
	v.connected = state.connected ? '1' : '0'
	refreshTimeVars(state, nowMs)
}

/** Marca a ligacao como (des)ligada; ao desligar o estado volta ao vazio. */
export function setConnected(state, connected, nowMs = Date.now()) {
	state.connected = connected
	if (!connected) {
		const keepCues = state.cues
		Object.assign(state, createState(), { cues: keepCues })
	}
	refreshAllVars(state, nowMs)
}

/** Aplica uma mensagem do motor ("playlist" ou "state"). Devolve true se alterou o estado. */
export function applyMessage(state, msg, nowMs = Date.now()) {
	if (!isObj(msg)) return false
	if (msg.type === 'playlist') {
		if (!Array.isArray(msg.cues)) return false
		state.cues = msg.cues.filter(isObj).map((q, i) => ({
			index: Number.isInteger(q.index) ? q.index : i,
			id: str(q.id),
			label: str(q.label),
			name: str(q.name),
			duration: num(q.duration),
			loops: bool(q.loops),
		}))
		state.project = str(msg.project) || state.project
		state.connected = true
		refreshAllVars(state, nowMs)
		return true
	}
	if (msg.type === 'state') {
		if (!isObj(msg.cue)) return false
		const c = msg.cue
		const e = isObj(msg.engine) ? msg.engine : {}
		const n = isObj(c.next) ? c.next : null
		state.project = str(msg.project)
		state.engine = { showMode: bool(e.showMode), testCard: bool(e.testCard), awaitingGo: bool(e.awaitingGo) }
		state.cue = {
			index: Number.isInteger(c.index) ? c.index : -1,
			id: str(c.id),
			label: str(c.label),
			name: str(c.name),
			state: str(c.state),
			elapsed: num(c.elapsed),
			remaining: num(c.remaining),
			duration: num(c.duration),
			infinite: bool(c.infinite),
			next: n ? { index: Number.isInteger(n.index) ? n.index : -1, id: str(n.id), label: str(n.label), name: str(n.name) } : null,
		}
		state.receivedAtMs = nowMs
		state.connected = true
		refreshAllVars(state, nowMs)
		return true
	}
	return false
}

/** Linha JSON de um comando para a API (so os comandos da lista branca do motor funcionam). */
export function buildCommand(name, args = {}, id) {
	const o = { cmd: name, ...args }
	if (id !== undefined) o.id = id
	return JSON.stringify(o)
}

export { TIME_VARS }
