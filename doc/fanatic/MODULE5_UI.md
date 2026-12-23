# Módulo 5 — Fanatic UI, HUD e Menu System

Código: `source/fanatic/ui` (alvo `bf_fanatic_ui`, depende só do runtime). Testes: `tests/fanatic/test_ui.cc`
(80 verificações). MainMenu padrão: `scripts/addons/fanatic_studio/runtime_data.py` + operador de criar projeto.

## Estado
| Item | Estado | Observação |
|---|---|---|
| Widgets: Panel, Text, Image, Button, ProgressBar, Crosshair, Toggle, Slider | ✅ | |
| Ancoragem, pivô, margens, escala por resolução, área segura, escala do usuário | ✅ | referência 1280x720, `set_reference` |
| Bindings por evento (barra, texto formatado, visibilidade, cor abaixo de limite, duas vias) | ✅ | só atualiza quando a variável MUDA |
| Animações (alpha, escala, deslocamento, fill) e estados Normal/Hover/Pressed/Focused/Disabled | ✅ | "reduzir movimento" aplica instantâneo |
| Mouse, touch (ponteiro), teclado e gamepad (navegação espacial, slider por direcional) | ✅ | ações `UIUp/Down/Left/Right/Accept/Cancel` |
| HUD padrão (mira, vida, stamina, munição, moedas, pontos, prompt de interação) + notificações | ✅ | |
| MainMenu, Pause, Settings, Controls, Credits, Loading como telas editáveis | ✅ | pilha de menus, "voltar", Cancel |
| Settings: áudio, UI, mouse, acessibilidade, qualidade, resolução; salvar/carregar | ✅ | perfis de qualidade aplicados também às texturas |
| Reconfiguração de controles pela UI | ✅ | usa `InputManager::begin_rebind` |
| Layout declarativo (`screen_to_text`/`load_screen_text`) com validação | ✅ | arquivo compartilhado com editor e IA |
| Cena `MainMenu` + `fanatic_runtime.json` em projeto novo | ✅ lógica Python | **não testado no Blender real** (usa `bpy.data.scenes.new`) |
| Desenhar UI no UPBGE | ✅ | Texto e formas; imagens ainda precisam de suporte de textura |
| Editor visual do HUD durante o jogo | ✅ | Menu de pausa: arrastar, adicionar, excluir, mostrar/ocultar e salvar |
| Ligação ao loop real do UPBGE / janela / cursor | ✅ | `KX_FanaticBridge` encaminha entrada e desenha o HUD |
| Texto: medição/quebra de linha, fontes, localização | ⬜ | |

## Exemplo mínimo (HUD + menu ligados ao jogo)
```cpp
UIManager ui; ui.set_screen_size(w, h);
build_hud(ui); build_main_menu(ui, "MEU JOGO"); build_pause_menu(ui);
build_loading_screen(ui, rt.scenes.loading_config);
UIRuntimeGlue glue(ui, rt);                 // eventos scene:/game:, pausa, loading, HUD x cutscene
ui.vars.set("Stamina", 62);                 // a barra atualiza sozinha
// por quadro: rt.tick(...); glue.update(dt); auto cmds = ui.build_draw_list();
```
Teclas padrão da UI: setas/WASD, Enter/Espaço, Esc; gamepad estilo SDL (A=0, B=1, D-Pad 11–14).
Evite ligar a ação `Pause` do runtime à mesma tecla que `UICancel` sem necessidade: a glue ignora o Cancel no
quadro em que a pausa abre, mas Esc fecha a pausa nos quadros seguintes (comportamento esperado).

## Personalizar o HUD (jogo e arquivo)

No jogo, pause e escolha **Editar HUD**. Arraste um elemento para movê-lo, use os botões do editor para
adicionar um dos tipos de widget existentes, alternar a visibilidade ou excluir o selecionado. **Salvar
layout** grava `fanatic_hud.layout` no diretório de trabalho do processo; o arquivo incluído na raiz do
repositório serve de ponto de partida, e o layout é carregado na próxima execução. O editor mantém ocultos
os itens já ocultos até que você os alterne.

O menu aberto pela tecla P também é personalizável pelo arquivo `fanatic_pause.layout`, ao lado do
arquivo `.blend`. O arquivo padrão nesta raiz demonstra as seis ações e posições sem sobreposição.
Edite texto, cores, posição, tipos ou eventos (`click=`); os nomes `Resume`, `EditHUD`, `Save`, `Load`,
`Settings` e `Exit` conectam as opções integradas. Um layout inválido é ignorado, mantendo o menu
padrão gerado pelo jogo.

Os perfis Baixo/Médio/Ultra também limitam a resolução amostrada das texturas usando os níveis mip já
disponíveis (até 1/4, 1/2 ou resolução integral, respectivamente). Isso não reduz o espaço de VRAM das
texturas originais; imagens sem mipmaps permanecem na resolução original.

O mesmo arquivo é a interface declarativa para edição manual ou por uma IA. Cada linha `w` cria um widget;
nomes de tipo aceitos: `Panel`, `Text`, `Image`, `Button`, `ProgressBar`, `Crosshair`, `Toggle` e `Slider`.
Exemplo:

```text
# fanatic ui v1
screen HUD layer=0 modal=0 interactive=0 safe=1
w Text CustomLabel Root amin=0.5,0.5 amax=0.5,0.5 omin=-120,80 omax=120,120 color=1,1,1,1 bg=0,0,0,0 fs=24 scale=1 align=1 fill=1 val=0 vmin=0 vmax=1 checked=0 visible=1 enabled=1 alpha=1 text="Vida: {0}" textvars="Health" textfmt="Vida: {0}"
```

`amin`/`amax` são âncoras (0 a 1); `omin`/`omax` são deslocamentos em pixels de referência (1280×720).
O arquivo também serializa cor, fundo, tamanho, escala, texto/imagem, estado visível, valores e eventos.
Bindings disponíveis: `fillvar` com `fillmin`/`fillmax`, `textvars` (variáveis separadas por `|`) com
`textfmt`, `visiblevar` com `visibleinvert`, `colorvar` com `colorthreshold`/`colorbelow`/`colornormal`,
e `bindvar` para sliders/toggles. Variáveis padrão do jogo: `Health`, `Stamina`, `Ammo`, `MagSize`,
`Coins`, `Score` e `Interact.Prompt`. Mudanças inválidas no arquivo são rejeitadas e o HUD padrão é mantido;
o erro é escrito no console.

Para IA ou código de jogo, edite o arquivo declarativo ou use `UIManager::load_screen_text()` /
`screen_to_text()`. Para adicionar tipos ou dados de jogo novos, estenda `WidgetType`/`Widget` e
`UIManager::draw_widget()` em `FUI_UI.*`, e conecte as novas variáveis no runtime. O consumidor atual do
UPBGE ainda não desenha `Image`; esse tipo pode ser criado e configurado no layout, mas precisa de suporte
de textura no renderer para aparecer na tela.
