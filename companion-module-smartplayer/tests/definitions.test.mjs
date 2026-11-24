import test from 'node:test'
import assert from 'node:assert/strict'
import { createState, applyMessage } from '../model.js'
import { getActions } from '../actions.js'
import { getFeedbacks } from '../feedbacks.js'
import { getPresets } from '../presets.js'
import { variableDefinitions } from '../variables.js'

function makeSelf() {
	const self = { model: createState(), sent: [], logs: [] }
	self.send = (name, args = {}) => self.sent.push([name, args])
	self.log = (level, msg) => self.logs.push([level, msg])
	applyMessage(self.model, {
		type: 'playlist',
		project: 'P',
		cues: [0, 1, 2].map((i) => ({ index: i, id: `Q${i}`, label: String(i + 1), name: `Cue ${i}`, duration: 10, loops: false })),
	})
	applyMessage(self.model, {
		type: 'state',
		engine: { showMode: true, testCard: false, awaitingGo: false },
		project: 'P',
		cue: { index: 1, id: 'Q1', label: '2', name: 'Cue 1', state: 'playing', elapsed: 1, remaining: 9, duration: 10, infinite: false, next: { index: 2, id: 'Q2', label: '3', name: 'Cue 2' } },
	})
	return self
}

test('presets so usam acoes, feedbacks e variaveis que existem', () => {
	const self = makeSelf()
	const actions = getActions(self)
	const feedbacks = getFeedbacks(self)
	const vars = new Set(variableDefinitions.map((v) => v.variableId))
	const presets = getPresets(self.model.cues)
	assert.ok(presets.length > 10)
	for (const p of presets) {
		for (const step of p.steps) for (const a of [...step.down, ...step.up]) assert.ok(actions[a.actionId], `acao em falta: ${a.actionId} (${p.name})`)
		for (const f of p.feedbacks) assert.ok(feedbacks[f.feedbackId], `feedback em falta: ${f.feedbackId} (${p.name})`)
		for (const m of String(p.style.text).matchAll(/\$\(smartplayer:([a-z_]+)\)/g)) assert.ok(vars.has(m[1]), `variavel em falta: ${m[1]} (${p.name})`)
	}
	assert.deepEqual([...new Set(presets.map((p) => p.category))], ['Cues', 'Transporte', 'Tempo restante', 'Modo Espetaculo'])
})

test('presets de cues vem da playlist e ficam limitados a 48', () => {
	const many = Array.from({ length: 80 }, (_, i) => ({ index: i, id: `Q${i}`, label: String(i + 1), name: `C${i}` }))
	const cueButtons = getPresets(many).filter((p) => p.category === 'Cues' && p.steps[0].down[0]?.actionId === 'play_cue')
	assert.equal(cueButtons.length, 48)
	assert.equal(getPresets([]).filter((p) => p.steps[0].down[0]?.actionId === 'play_cue').length, 0)
})

test('as acoes mandam so comandos da lista branca com os argumentos certos', () => {
	const self = makeSelf()
	const a = getActions(self)
	a.play_cue.callback({ options: { cue: '2', paused: true, cut: false } })
	a.play_next.callback({ options: {} })
	a.play_prev.callback({ options: {} })
	a.pause.callback({ options: {} })
	a.stop.callback({ options: {} })
	a.seek_remaining.callback({ options: { seconds: 10 } })
	a.show_mode.callback({ options: { mode: 'toggle' } }) // showMode esta ligado -> desliga
	a.test_card.callback({ options: { mode: 'on' } })
	a.resume_show.callback({ options: {} })
	a.panic.callback({ options: {} })
	assert.deepEqual(self.sent, [
		['play', { cue: 2, paused: true, cut: false }],
		['play', { cue: 2 }],
		['play', { cue: 0 }],
		['transport', { action: 'pause' }],
		['transport', { action: 'stop' }],
		['seek_remaining', { time: 10 }],
		['set_show_mode', { on: false }],
		['set_test_card', { on: true }],
		['resume_show', {}],
		['panic', {}],
	])
	const allowed = new Set(['ping', 'get_status', 'play', 'transport', 'seek', 'seek_remaining', 'set_show_mode', 'set_test_card', 'resume_show', 'discard_resume', 'fade_out', 'fade_out_hold', 'panic'])
	for (const [name] of self.sent) assert.ok(allowed.has(name), name)
})

test('indice de cue invalido e fronteiras nao enviam nada', () => {
	const self = makeSelf()
	const a = getActions(self)
	a.play_cue.callback({ options: { cue: 'abc' } })
	a.play_cue.callback({ options: { cue: -1 } })
	self.model.cue.index = 0
	a.play_prev.callback({ options: {} }) // ja na primeira
	self.model.cue.next = null
	self.model.cue.index = 2
	a.play_next.callback({ options: {} }) // ja na ultima
	assert.deepEqual(self.sent, [])
	assert.equal(self.logs.length, 2)
})

test('feedbacks de tempo so disparam a tocar e abaixo do limite', () => {
	const self = makeSelf() // remaining 9
	const f = getFeedbacks(self)
	assert.equal(f.remaining_danger.callback({ options: { seconds: 10 } }), true)
	assert.equal(f.remaining_danger.callback({ options: { seconds: 5 } }), false)
	assert.equal(f.state.callback({ options: { state: 'playing' } }), true)
	assert.equal(f.cue_active.callback({ options: { cue: 1 } }), true)
	assert.equal(f.cue_active.callback({ options: { cue: 0 } }), false)
	assert.equal(f.show_mode.callback({ options: {} }), true)
	self.model.cue.state = 'paused'
	assert.equal(f.remaining_danger.callback({ options: { seconds: 10 } }), false)
})
