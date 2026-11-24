import { combineRgb } from '@companion-module/base'

const white = combineRgb(255, 255, 255)
const black = combineRgb(0, 0, 0)
const green = combineRgb(27, 94, 32)
const blue = combineRgb(40, 53, 147)
const orange = combineRgb(230, 81, 0)
const red = combineRgb(198, 40, 40)
const grey = combineRgb(55, 55, 55)

// "smartplayer" e o shortname do modulo: o Companion troca-o pelo nome da ligacao ao aplicar o preset.
const V = (id) => `$(smartplayer:${id})`

const button = (category, name, text, bgcolor, actionId, options = {}, feedbacks = [], size = 'auto') => ({
	category,
	name,
	type: 'button',
	style: { text, size, color: white, bgcolor },
	steps: [{ down: actionId ? [{ actionId, options }] : [], up: [] }],
	feedbacks,
})

const MAX_CUE_PRESETS = 48

/** Presets em quatro categorias; os da categoria Cues vem da playlist do motor (ate 48). */
export function getPresets(cues = []) {
	const presets = []

	for (const q of cues.slice(0, MAX_CUE_PRESETS)) {
		presets.push(
			button(
				'Cues',
				`Cue ${q.label || q.index + 1}: ${q.name}`,
				`${q.label || q.index + 1}\\n${q.name}`,
				grey,
				'play_cue',
				{ cue: q.index, paused: false, cut: false },
				[{ feedbackId: 'cue_active', options: { cue: q.index }, style: { bgcolor: green, color: white } }],
			),
		)
	}
	presets.push(button('Cues', 'Cue seguinte', 'SEG.\\n>>', blue, 'play_next'))
	presets.push(button('Cues', 'Cue anterior', '<<\\nANT.', blue, 'play_prev'))

	presets.push(
		button('Transporte', 'Pausa / retomar', 'PAUSA', orange, 'toggle', {}, [
			{ feedbackId: 'state', options: { state: 'paused' }, style: { bgcolor: red, color: white } },
		]),
	)
	presets.push(button('Transporte', 'Parar (preto)', 'PARAR', red, 'stop', {}, [
		{ feedbackId: 'state', options: { state: 'stopped' }, style: { bgcolor: grey, color: white } },
	]))
	presets.push(button('Transporte', 'Retomar', 'RETOMAR', green, 'resume'))
	presets.push(button('Transporte', 'PANIC (parar tudo, preto)', 'PANIC', red, 'panic'))

	const timeFeedbacks = [
		{ feedbackId: 'remaining_warn', options: { seconds: 30 }, style: { bgcolor: orange, color: white } },
		{ feedbackId: 'remaining_danger', options: { seconds: 10 }, style: { bgcolor: red, color: white } },
	]
	presets.push({
		category: 'Tempo restante',
		name: 'Tempo restante (laranja 30 s, vermelho 10 s)',
		type: 'button',
		style: { text: `${V('time_remaining')}\\n${V('cue_name')}`, size: 'auto', color: white, bgcolor: black },
		steps: [{ down: [], up: [] }],
		feedbacks: timeFeedbacks,
	})
	presets.push({
		category: 'Tempo restante',
		name: 'Tempo restante (so o tempo)',
		type: 'button',
		style: { text: V('time_remaining'), size: '24', color: white, bgcolor: black },
		steps: [{ down: [], up: [] }],
		feedbacks: timeFeedbacks,
	})
	presets.push({
		category: 'Tempo restante',
		name: 'Cue no ar',
		type: 'button',
		style: { text: `${V('cue_label')}\\n${V('cue_name')}`, size: 'auto', color: white, bgcolor: black },
		steps: [{ down: [], up: [] }],
		feedbacks: [{ feedbackId: 'state', options: { state: 'playing' }, style: { bgcolor: green, color: white } }],
	})
	presets.push({
		category: 'Tempo restante',
		name: 'Cue seguinte',
		type: 'button',
		style: { text: `SEGUINTE\\n${V('next_cue_name')}`, size: 'auto', color: white, bgcolor: black },
		steps: [{ down: [], up: [] }],
		feedbacks: [],
	})
	for (const s of [30, 20, 10]) {
		presets.push(button('Tempo restante', `Ir para faltar ${s} s`, `ULT.\\n${s} s`, blue, 'seek_remaining', { seconds: s }))
	}

	presets.push(
		button('Modo Espetaculo', 'Modo Espetaculo (alternar)', 'MODO\\nESPET.', grey, 'show_mode', { mode: 'toggle' }, [
			{ feedbackId: 'show_mode', options: {}, style: { bgcolor: red, color: white } },
		]),
	)
	presets.push(
		button('Modo Espetaculo', 'Cartao de teste (alternar)', 'CARTAO\\nTESTE', grey, 'test_card', { mode: 'toggle' }, [
			{ feedbackId: 'test_card', options: {}, style: { bgcolor: blue, color: white } },
		]),
	)
	presets.push(
		button('Modo Espetaculo', 'Retomar o show', 'RETOMAR\\nSHOW', green, 'resume_show', {}, [
			{ feedbackId: 'awaiting_go', options: {}, style: { bgcolor: orange, color: white } },
		]),
	)
	presets.push(button('Modo Espetaculo', 'Descartar a posicao guardada', 'DESCARTAR\\nPOSICAO', grey, 'discard_resume'))
	presets.push({
		category: 'Modo Espetaculo',
		name: 'Ligado ao motor',
		type: 'button',
		style: { text: 'MOTOR', size: 'auto', color: white, bgcolor: red },
		steps: [{ down: [], up: [] }],
		feedbacks: [{ feedbackId: 'connected', options: {}, style: { bgcolor: green, color: white } }],
	})

	return presets
}
