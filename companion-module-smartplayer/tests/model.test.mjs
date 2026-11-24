import test from 'node:test'
import assert from 'node:assert/strict'
import { createState, applyMessage, interpolatedRemaining, interpolatedElapsed, formatTime, buildCommand, refreshTimeVars } from '../model.js'

const playlist = {
	type: 'playlist',
	project: 'Show Teste',
	cues: [
		{ index: 0, id: 'A1', label: '1', name: 'Abertura', duration: 30, loops: false },
		{ index: 1, id: 'A2', label: '2', name: 'Video B', duration: 12.5, loops: false },
		{ index: 2, id: 'A3', label: '3', name: 'Final', duration: 0, loops: true },
	],
}

const stateMsg = (over = {}) => ({
	type: 'state',
	serverTimeMs: 1000,
	engine: { version: '1.0', uptime: 5, fps: 59.9, showMode: false, testCard: false, awaitingGo: false, resumeCueId: '', resumeTime: 0, recovered: false },
	project: 'Show Teste',
	cue: {
		index: 1, id: 'A2', label: '2', name: 'Video B', state: 'playing', error: '',
		elapsed: 2, remaining: 10.5, duration: 12.5, pass: 1, infinite: false,
		next: { index: 2, id: 'A3', label: '3', name: 'Final' },
		...over,
	},
	countdown: {},
	outputs: [],
})

test('formatTime arredonda para cima e usa h:mm:ss a partir de 1 h', () => {
	assert.equal(formatTime(0.2), '00:01')
	assert.equal(formatTime(0), '00:00')
	assert.equal(formatTime(65), '01:05')
	assert.equal(formatTime(3599.2), '1:00:00')
	assert.equal(formatTime(3725), '1:02:05')
	assert.equal(formatTime(-3), '00:00')
	assert.equal(formatTime(NaN), '00:00')
	assert.equal(formatTime(Infinity), '00:00')
})

test('interpolatedRemaining desce com o tempo so quando a tocar e nunca fica negativa', () => {
	const s = createState()
	applyMessage(s, playlist, 0)
	applyMessage(s, stateMsg(), 10_000)
	assert.equal(interpolatedRemaining(s, 10_000), 10.5)
	assert.ok(Math.abs(interpolatedRemaining(s, 12_000) - 8.5) < 1e-9)
	assert.equal(interpolatedRemaining(s, 99_000), 0)
	applyMessage(s, stateMsg({ state: 'paused' }), 10_000)
	assert.equal(interpolatedRemaining(s, 15_000), 10.5)
	applyMessage(s, stateMsg({ state: 'stopped', remaining: 0 }), 10_000)
	assert.equal(interpolatedRemaining(s, 15_000), 0)
})

test('interpolatedElapsed sobe a tocar e nao passa da duracao', () => {
	const s = createState()
	applyMessage(s, stateMsg(), 0)
	assert.ok(Math.abs(interpolatedElapsed(s, 3_000) - 5) < 1e-9)
	assert.equal(interpolatedElapsed(s, 60_000), 12.5)
})

test('applyMessage playlist + state preenche estado e variaveis', () => {
	const s = createState()
	assert.equal(s.vars.connected, '0')
	assert.equal(applyMessage(s, playlist, 0), true)
	assert.equal(applyMessage(s, stateMsg(), 0), true)
	assert.equal(s.cues.length, 3)
	assert.equal(s.vars.project, 'Show Teste')
	assert.equal(s.vars.cue_id, 'A2')
	assert.equal(s.vars.cue_label, '2')
	assert.equal(s.vars.cue_name, 'Video B')
	assert.equal(s.vars.next_cue_name, 'Final')
	assert.equal(s.vars.state, 'playing')
	assert.equal(s.vars.show_mode, '0')
	assert.equal(s.vars.awaiting_go, '0')
	assert.equal(s.vars.time_remaining, '00:11')
	assert.equal(s.vars.time_remaining_s, '10.5')
	assert.equal(s.vars.time_elapsed, '00:02')
	assert.equal(s.vars.time_duration, '00:13')
	assert.equal(s.vars.connected, '1')
})

test('refreshTimeVars atualiza so as variaveis de tempo a partir do relogio local', () => {
	const s = createState()
	applyMessage(s, stateMsg(), 0)
	refreshTimeVars(s, 4_000)
	assert.equal(s.vars.time_remaining, '00:07')
	assert.equal(s.vars.time_remaining_s, '6.5')
	assert.equal(s.vars.cue_id, 'A2')
})

test('cue infinita mostra --:-- em vez de um tempo', () => {
	const s = createState()
	applyMessage(s, stateMsg({ infinite: true, remaining: 0 }), 0)
	assert.equal(s.vars.time_remaining, '--:--')
})

test('sem cue (parado) as variaveis ficam vazias e o tempo a zero', () => {
	const s = createState()
	applyMessage(s, stateMsg({ index: -1, id: '', label: '', name: '', state: 'stopped', elapsed: 0, remaining: 0, duration: 0, next: null }), 0)
	assert.equal(s.vars.cue_id, '')
	assert.equal(s.vars.next_cue_name, '')
	assert.equal(s.vars.time_remaining, '00:00')
})

test('mensagens invalidas sao ignoradas sem alterar o estado', () => {
	const s = createState()
	applyMessage(s, stateMsg(), 0)
	const before = JSON.stringify(s.vars)
	for (const bad of [null, undefined, 42, 'x', [], {}, { type: 'state' }, { type: 'state', cue: 5 }, { type: 'playlist', cues: 'x' }, { type: 'wat' }]) {
		assert.equal(applyMessage(s, bad, 1), false)
	}
	assert.equal(JSON.stringify(s.vars), before)
})

test('campos com tipos errados nao rebentam nem entram nas variaveis', () => {
	const s = createState()
	assert.equal(applyMessage(s, stateMsg({ remaining: 'abc', elapsed: null, name: 7, id: { x: 1 } }), 0), true)
	assert.equal(s.vars.time_remaining, '00:00')
	assert.equal(s.vars.cue_name, '')
	assert.equal(s.vars.cue_id, '')
})

test('buildCommand', () => {
	assert.equal(buildCommand('play', { cue: 2 }), '{"cmd":"play","cue":2}')
	assert.equal(buildCommand('ping'), '{"cmd":"ping"}')
	assert.equal(buildCommand('transport', { action: 'pause' }, 7), '{"cmd":"transport","action":"pause","id":7}')
})
