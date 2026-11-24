// Teste manual: liga ao motor, imprime a playlist e o estado (~2 s) e sai.
// Uso: node scripts/smoke.mjs [host] [porta] [token]
import { createState, applyMessage } from '../model.js'

const [host = '127.0.0.1', port = '8088', token = ''] = process.argv.slice(2)
const url = `ws://${host}:${port}/api/v1/ws${token ? `?token=${encodeURIComponent(token)}` : ''}`
const state = createState()
let received = 0

console.log(`A ligar a ${url.replace(/token=.*/, 'token=***')}`)
const ws = new WebSocket(url)
const timeout = setTimeout(() => {
	console.error('Sem resposta em 10 s')
	process.exit(2)
}, 10_000)

ws.onopen = () => console.log('Ligado.')
ws.onerror = () => console.error('Erro de ligacao (IP, porta, token, API ligada?)')
ws.onclose = () => {
	console.log('Ligacao fechada.')
	process.exit(received > 0 ? 0 : 1)
}
ws.onmessage = (ev) => {
	let msg
	try {
		msg = JSON.parse(ev.data)
	} catch {
		return
	}
	if (!applyMessage(state, msg)) return
	received++
	if (msg.type === 'playlist') {
		console.log(`Playlist "${msg.project}": ${state.cues.length} cue(s)`)
		for (const q of state.cues) console.log(`  [${q.index}] ${q.label} ${q.name} (${q.duration}s${q.loops ? ', loop' : ''})`)
	} else {
		console.log(
			`state=${state.vars.state} cue=${state.vars.cue_id}/${state.vars.cue_name} ` +
				`remaining=${msg.cue.remaining} (${state.vars.time_remaining}) next=${state.vars.next_cue_name}`,
		)
	}
	if (received >= 12) {
		clearTimeout(timeout)
		ws.close()
	}
}
