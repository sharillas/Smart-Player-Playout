// Variaveis do modulo (os valores vivem em model.js -> state.vars).
export const variableDefinitions = [
	{ variableId: 'time_remaining', name: 'Tempo restante da cue no ar (mm:ss, h:mm:ss a partir de 1 h; --:-- em loop infinito)' },
	{ variableId: 'time_remaining_s', name: 'Tempo restante em segundos (uma casa decimal)' },
	{ variableId: 'time_elapsed', name: 'Tempo decorrido da cue no ar (mm:ss)' },
	{ variableId: 'time_duration', name: 'Duracao da cue no ar (mm:ss)' },
	{ variableId: 'cue_id', name: 'ID da cue no ar' },
	{ variableId: 'cue_label', name: 'Numero (rotulo) da cue no ar' },
	{ variableId: 'cue_name', name: 'Nome da cue no ar' },
	{ variableId: 'next_cue_name', name: 'Nome da cue seguinte' },
	{ variableId: 'state', name: 'Estado: playing, paused, stopped ou loading' },
	{ variableId: 'show_mode', name: 'Modo Espetaculo ligado (1) ou desligado (0)' },
	{ variableId: 'awaiting_go', name: 'A espera de go depois de um reinicio do PC (1/0)' },
	{ variableId: 'project', name: 'Nome do projeto' },
	{ variableId: 'connected', name: 'Ligado ao motor (1/0)' },
]
