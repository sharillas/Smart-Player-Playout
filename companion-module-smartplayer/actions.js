// Acoes: cada uma traduz-se num comando da lista branca da API do motor.

function cueChoices(self) {
	const cues = self.model.cues
	if (cues.length === 0) return [{ id: 0, label: '1' }]
	return cues.map((q) => ({ id: q.index, label: `${q.label || q.index + 1} - ${q.name}` }))
}

const toggleOptions = [
	{
		id: 'mode',
		type: 'dropdown',
		label: 'Modo',
		default: 'toggle',
		choices: [
			{ id: 'on', label: 'Ligar' },
			{ id: 'off', label: 'Desligar' },
			{ id: 'toggle', label: 'Alternar' },
		],
	},
]

const wantOn = (mode, current) => (mode === 'toggle' ? !current : mode === 'on')

export function getActions(self) {
	return {
		play_cue: {
			name: 'Tocar cue',
			description: 'Toca a cue escolhida na playlist (a lista vem do motor; podes escrever um indice a partir de 0).',
			options: [
				{ id: 'cue', type: 'dropdown', label: 'Cue', default: 0, choices: cueChoices(self), allowCustom: true, tooltip: 'Indice da cue, a partir de 0' },
				{ id: 'paused', type: 'checkbox', label: 'Ficar pronta (pausada no 1.o frame)', default: false },
				{ id: 'cut', type: 'checkbox', label: 'Corte seco (sem crossfade nem fade in)', default: false },
			],
			callback: ({ options }) => {
				const cue = Number.parseInt(String(options.cue), 10)
				if (!Number.isInteger(cue) || cue < 0) return self.log('warn', `Indice de cue invalido: ${options.cue}`)
				self.send('play', { cue, paused: !!options.paused, cut: !!options.cut })
			},
		},
		play_next: {
			name: 'Tocar a cue seguinte',
			options: [],
			callback: () => {
				const m = self.model
				const idx = m.cue.next ? m.cue.next.index : m.cue.index < 0 ? 0 : m.cue.index + 1
				if (idx >= 0 && idx < m.cues.length) self.send('play', { cue: idx })
			},
		},
		play_prev: {
			name: 'Tocar a cue anterior',
			options: [],
			callback: () => {
				const idx = self.model.cue.index - 1
				if (idx >= 0) self.send('play', { cue: idx })
			},
		},
		pause: { name: 'Pausa', options: [], callback: () => self.send('transport', { action: 'pause' }) },
		resume: { name: 'Retomar', options: [], callback: () => self.send('transport', { action: 'resume' }) },
		toggle: { name: 'Pausa / retomar (alternar)', options: [], callback: () => self.send('transport', { action: 'toggle' }) },
		stop: { name: 'Parar (preto)', options: [], callback: () => self.send('transport', { action: 'stop' }) },
		panic: {
			name: 'PANIC (parar tudo, preto, recomecar do zero)',
			description: 'Para todas as cues ja (sem fade), deixa a saida preta e o show recomeca do zero. Sem confirmacao.',
			options: [],
			callback: () => self.send('panic'),
		},
		seek_remaining: {
			name: 'Ir para faltar N segundos',
			description: 'Salta para o ponto em que faltam N segundos para o fim da cue no ar.',
			options: [{ id: 'seconds', type: 'number', label: 'Faltam (s)', default: 10, min: 0, max: 86400 }],
			callback: ({ options }) => {
				const t = Number(options.seconds)
				if (Number.isFinite(t) && t >= 0) self.send('seek_remaining', { time: t })
			},
		},
		show_mode: {
			name: 'Modo Espetaculo',
			options: toggleOptions,
			callback: ({ options }) => self.send('set_show_mode', { on: wantOn(options.mode, self.model.engine.showMode) }),
		},
		test_card: {
			name: 'Cartao de teste',
			options: toggleOptions,
			callback: ({ options }) => self.send('set_test_card', { on: wantOn(options.mode, self.model.engine.testCard) }),
		},
		resume_show: { name: 'Retomar o show (depois de reiniciar o PC)', options: [], callback: () => self.send('resume_show') },
		discard_resume: { name: 'Descartar a posicao guardada', options: [], callback: () => self.send('discard_resume') },
	}
}
