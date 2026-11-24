import { combineRgb } from '@companion-module/base'
import { interpolatedRemaining } from './model.js'

const green = combineRgb(27, 94, 32)
const orange = combineRgb(230, 81, 0)
const red = combineRgb(198, 40, 40)
const blue = combineRgb(40, 53, 147)
const white = combineRgb(255, 255, 255)

// Nomes dos feedbacks que dependem do relogio local (reavaliados a 10 Hz enquanto toca).
export const TIME_FEEDBACKS = ['remaining_warn', 'remaining_danger']

function below(self, seconds) {
	const c = self.model.cue
	if (c.state !== 'playing' || c.infinite) return false
	const n = Number(seconds)
	return Number.isFinite(n) && interpolatedRemaining(self.model, Date.now()) < n
}

const secondsOption = (def) => [{ id: 'seconds', type: 'number', label: 'Segundos', default: def, min: 1, max: 3600 }]

export function getFeedbacks(self) {
	return {
		state: {
			type: 'boolean',
			name: 'Estado: a tocar / pausa / parado',
			defaultStyle: { bgcolor: green, color: white },
			options: [
				{
					id: 'state',
					type: 'dropdown',
					label: 'Estado',
					default: 'playing',
					choices: [
						{ id: 'playing', label: 'A tocar' },
						{ id: 'paused', label: 'Em pausa' },
						{ id: 'stopped', label: 'Parado' },
					],
				},
			],
			callback: ({ options }) => self.model.cue.state === options.state,
		},
		cue_active: {
			type: 'boolean',
			name: 'Cue no ar (por indice)',
			defaultStyle: { bgcolor: green, color: white },
			options: [{ id: 'cue', type: 'number', label: 'Indice da cue (a partir de 0)', default: 0, min: 0, max: 100000 }],
			callback: ({ options }) => self.model.cue.index === Number(options.cue) && self.model.cue.state !== 'stopped',
		},
		remaining_warn: {
			type: 'boolean',
			name: 'Tempo restante abaixo de N s (aviso)',
			defaultStyle: { bgcolor: orange, color: white },
			options: secondsOption(30),
			callback: ({ options }) => below(self, options.seconds),
		},
		remaining_danger: {
			type: 'boolean',
			name: 'Tempo restante abaixo de M s (perigo)',
			defaultStyle: { bgcolor: red, color: white },
			options: secondsOption(10),
			callback: ({ options }) => below(self, options.seconds),
		},
		show_mode: {
			type: 'boolean',
			name: 'Modo Espetaculo ligado',
			defaultStyle: { bgcolor: red, color: white },
			options: [],
			callback: () => self.model.engine.showMode,
		},
		awaiting_go: {
			type: 'boolean',
			name: 'A espera de go (depois de reiniciar o PC)',
			defaultStyle: { bgcolor: orange, color: white },
			options: [],
			callback: () => self.model.engine.awaitingGo,
		},
		test_card: {
			type: 'boolean',
			name: 'Cartao de teste ligado',
			defaultStyle: { bgcolor: blue, color: white },
			options: [],
			callback: () => self.model.engine.testCard,
		},
		connected: {
			type: 'boolean',
			name: 'Ligado ao motor',
			defaultStyle: { bgcolor: green, color: white },
			options: [],
			callback: () => self.model.connected,
		},
	}
}
