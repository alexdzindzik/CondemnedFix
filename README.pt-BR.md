# CondemnedFix

[![Build](https://github.com/alexdzindzik/CondemnedFix/actions/workflows/build.yml/badge.svg)](https://github.com/alexdzindzik/CondemnedFix/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

[English](README.md) | **Português (Brasil)**

Modernização e pacote de correções **100% não-destrutivo** (via wrapper `dinput8.dll`) para **Condemned: Criminal Origins** (versão Steam, x86) no Windows 10/11.

> Nenhuma alteração é feita no `Condemned.exe` ou em qualquer arquivo original do jogo. Todas as correções atuam apenas em memória em tempo de execução via *AoB pattern scanning*, *COM wrapping* e *IAT/call-site hooking*.

---

## Principais Recursos

- **DirectInput HID FPS Fix (`DirectInputFpsFix`):** Faz cache da enumeração `IDirectInput8::EnumDevices` e filtra dispositivos HID extras do Windows 10/11, eliminando a queda progressiva de FPS para < 15 FPS após alguns minutos de jogo.
- **Limitador de FPS de Alta Precisão (`MaxFPS`):** Pacing com `QueryPerformanceCounter` + `timeBeginPeriod(1)` diretamente no call site interno `EnginePresent`, mantendo `60` FPS estáveis (evita bugs de física em escadas/rampas da engine LithTech) sem quebrar Steam Overlay, DXVK ou ReShade.
- **Borderless Windowed Real + Alt+Tab Seguro + DPI Awareness:** Força o modo janela sem bordas nativamente na engine (`g_CV_Windowed = 1`), neutraliza o ciclo `ShutdownRenderer`/`ReinitRenderer` ao trocar de janela (zero `D3DERR_DEVICELOST` ou fechamento ao dar `Alt+Tab`, inclusive em telas de carregamento) e habilita *Per-Monitor V2 DPI Awareness*.
- **Resolução Nativa + Proporção Hor+ + FOV Customizável:** Detecta automaticamente a resolução nativa do monitor (`1080p`, `1440p`, `4K`, `21:9`, `32:9`) antes da inicialização do `CInterfaceResMgr`, garantindo menus e HUD proporcionais e em tela cheia, sem barras pretas e com ajuste opcional de `FovY`.
- **Gráficos Aprimorados (`AnisotropicFiltering`, `MSAA`):** Força filtragem anisotrópica até **16x** e anti-aliasing nativo por hardware **MSAA** (`2x`, `4x`, `8x`) mesmo em modo Borderless Windowed.
- **Skip Intro Inteligente (`SkipIntro`):** Pula apenas os vídeos de logotipos iniciais da publicadora, preservando cutscenes da campanha e créditos.
- **Melhorias de Mouse (`MouseBufferFix`, `RawMouseInput`):** Expande o buffer DirectInput do mouse (`DIPROP_BUFFERSIZE` de `16` para `256`) contra engasgos em mouses 500–1000 Hz e oferece injeção opcional de deltas puros via `WM_INPUT` (Raw Input).
- **Proteção e Modo Portátil de Saves (`VerifySaveDirectory`, `PortableSaves`):** Verifica permissões de escrita na pasta de saves (`Public\Documents\Monolith Productions\Condemned`) ao iniciar e permite redirecionar opcionalmente saves e `settings.cfg` para `<PastaDoJogo>\Saves`.
- **Suporte Opcional a Controle XInput (`EnableXInput`):** Tradutor XInput nativo via `SendInput` (desativado por padrão para quem já usa Steam Input).
- **Diagnóstico Completo (`CondemnedFix.log`):** Registra patches aplicados, carregamentos dinâmicos de DLLs (incluindo subsistema de áudio `SndDrv.dll` / DSOAL) e backtrace/registradores VEH em caso de crash.

---

## Instalação (Usuários)

1. Baixe a release e copie `dinput8.dll` (e opcionalmente `CondemnedFix.ini`) para a pasta onde está `Condemned.exe`  
   (padrão Steam: `...\SteamLibrary\steamapps\common\Condemned Criminal Origins\`).
2. Inicie o jogo normalmente pela Steam (escolha **Jogar Condemned: Criminal Origins**). Se `CondemnedFix.ini` não existir, ele será gerado automaticamente na primeira execução.
3. Para desinstalar, remova `dinput8.dll`, `CondemnedFix.ini` e `CondemnedFix.log` (e a pasta `Saves`, caso tenha ativado `PortableSaves = 1`).

---

## Referência de Configuração (`CondemnedFix.ini`)

| Seção | Chave | Padrão | Valores / Descrição |
| :--- | :--- | :---: | :--- |
| `[Fixes]` | `DirectInputFpsFix` | `1` | `1` ativa cache/filtro HID DirectInput; `0` desativa |
| `[Fixes]` | `AllowDirectInputGamepads` | `0` | `1` permite gamepads/joysticks na enumeração DirectInput; `0` filtra extras |
| `[Performance]` | `MaxFPS` | `60` | `0` = ilimitado; `1..1000` = limite em FPS (`60` recomendado) |
| `[Display]` | `Width` / `Height` | `0` | `0` = resolução nativa automática; `-1` = `settings.cfg` do jogo; `>= 640x480` = customizada |
| `[Display]` | `FixAspectRatio` | `1` | `1` aplica Hor+ sem barras pretas em qualquer proporção; `0` desativa |
| `[Display]` | `FovY` | `0` | `0` = padrão Hor+ (`~64.37°` V / `~96.3°` H em 16:9); ou `45..110` graus |
| `[Display]` | `BorderlessWindowed` | `1` | `1` força Borderless Windowed e Alt+Tab seguro; `0` desativa |
| `[Display]` | `VSync` | `-1` | `-1` = padrão do jogo; `0` = desligado; `1` = ligado |
| `[Display]` | `DpiAware` | `1` | `1` ativa Per-Monitor V2 DPI Awareness; `0` desativa |
| `[Graphics]` | `AnisotropicFiltering` | `16` | `0` = padrão do jogo; `2..16` = força filtro anisotrópico (limitado pela GPU) |
| `[Graphics]` | `MSAA` | `4` | `0` = padrão/desligado; `2..8` = força MSAA por hardware |
| `[QoL]` | `SkipIntro` | `1` | `1` pula apenas logotipos iniciais; `0` reproduz tudo |
| `[Input]` | `MouseBufferFix` | `1` | `1` aumenta `DIPROP_BUFFERSIZE` do mouse para `256`; `0` desativa |
| `[Input]` | `RawMouseInput` | `0` | `1` injeta deltas puros `WM_INPUT` no mouse DirectInput; `0` desativa |
| `[Save]` | `VerifySaveDirectory` | `1` | `1` valida criação/escrita na pasta de saves ao iniciar; `0` desativa |
| `[Save]` | `PortableSaves` | `0` | `1` redireciona saves e `settings.cfg` para `<PastaDoJogo>\Saves`; `0` usa `Public\Documents` |
| `[Gamepad]` | `EnableXInput` | `0` | `0` = desligado (recomendado com Steam Input); `1` = ativa tradutor XInput nativo |
| `[Gamepad]` | `Deadzone` | `0.18` | Zona morta radial dos analógicos (`0.05` a `0.50`) |
| `[Gamepad]` | `LookSensitivity` | `1.0` | Sensibilidade da câmera no analógico direito (`0.1` a `5.0`) |
| `[Gamepad]` | `InvertY` | `0` | `1` inverte eixo Y da câmera no analógico direito; `0` normal |
| `[Debug]` | `EnableLog` | `1` | `1` grava `CondemnedFix.log`; `0` desativa |
| `[Debug]` | `LogLevel` | `2` | `0` = Off, `1` = Warn/Error, `2` = Info, `3` = Debug |

---

## Compatibilidade e Dicas Importantes

### Soft Shadows vs MSAA
Na engine LithTech Jupiter EX, a opção **Soft Shadows** do menu do jogo conflita visualmente com anti-aliasing por hardware (`MSAA > 0`). Caso use `MSAA = 4` (padrão do fix), recomenda-se deixar **Soft Shadows desligado** nas opções gráficas do jogo (as sombras stencil padrão funcionam normalmente com MSAA).

### Steam Overlay, DXVK e ReShade
Por atuar via `dinput8.dll` e interceptar o call site interno `EnginePresent` dentro do `Condemned.exe`, o fix **não** substitui `d3d9.dll`. Você pode combinar normalmente com o **Steam Overlay**, **DXVK** (`d3d9.dll` opcional) ou **ReShade**.  
*(Nota: caso não veja o Steam Overlay, confirme nas propriedades do jogo na Steam se "Ativar o Painel Steam durante os jogos" está marcado e execute o jogo pelo cliente Steam em execução normal).*

### Áudio 3D EAX 4.0 (DSOAL + OpenAL Soft)
O port de PC original usa DirectSound3D + EAX 4.0 (descontinuados desde o Windows Vista). O jogo já funciona em modo software, mas para restaurar áudio posicional HRTF e reverberação EAX completas:
1. Baixe a release mais recente do **DSOAL** (versão **x86 / 32-bit**).
2. Copie `dsound.dll`, `dsoal-aldrv.dll` e `alsoft.ini` para a pasta do `Condemned.exe`.
3. O `CondemnedFix.log` detectará automaticamente o wrapper ao carregar `SndDrv.dll`.

### Controles (Steam Input vs `EnableXInput = 1`)
- Se você usa **Steam Input** (controle funcionando direto pela Steam), mantenha **`EnableXInput = 0`** (padrão) para evitar duplo comando.
- Caso jogue sem Steam Input e ative **`EnableXInput = 1`**, o mapeamento padrão emula teclado/mouse:
  - **Analógico Esq.:** `W/A/S/D` | **LS (click):** Correr (`Shift Esq.`) | **Analógico Dir.:** Câmera (Mouse)
  - **RT:** Atacar / Atirar / Clique Menu (`Botão Esq. Mouse`) | **LT:** Bloquear (`Botão Dir. Mouse`) | **Y:** Taser (`Botão Meio Mouse`)
  - **A:** Usar/Pegar (`E`) | **B:** Agachar (`C`) | **X:** Recarregar/Munição (`R`)
  - **LB:** Lanterna (`F`) | **RB:** Chute (`Espaço`) | **RS (click):** Ferramenta Forense (`T`)
  - **Start:** Menu (`Esc`) | **Back:** Objetivos (`Tab`) | **D-Pad:** Setas direcionais
- **Dica do port de PC:** em perfis novos criados pela primeira vez no Condemned de PC, as ações *Fire/Attack*, *Block* e *Taser* às vezes vêm sem tecla atribuída no menu do jogo. Entre em **Options > Controls** e vincule **Attack = Left Mouse**, **Block = Right Mouse** e **Taser = Middle Mouse**.

### Cutscenes Ausentes na Versão Steam (Nota Informativa)
Alguns usuários relatam que a compilação da Steam possui arquivos de vídeo `.bik` corrompidos ou ausentes em comparação à versão física em disco. Por razões de direitos autorais, **este repositório não distribui arquivos originais do jogo**; consulte a página do jogo na **PCGamingWiki** para instruções sobre pacotes comunitários de restauração de cutscenes, se necessário.

---

## Compilação (Desenvolvedores)

Requer **Visual Studio 2022** (ou Build Tools com toolset **MSVC x86** / Windows SDK) e **CMake 3.20+** + **Ninja**.

> **Importante (Windows em PT-BR ou outro idioma não-inglês):** defina `VSLANG=1033` no shell antes de configurar/compilar para que o Ninja interprete corretamente as dependências de headers (`/showIncludes`) e não deixe arquivos `.obj` desatualizados após edições em `.h`.

```bat
set VSLANG=1033
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --clean-first
```

O binário gerado estará em `build\dinput8.dll` (x86, CRT estático `/MT`, zero dependências externas além de DLLs nativas do sistema).

---

## Licença

Distribuído sob a licença **MIT**. Veja [LICENSE](LICENSE) para mais detalhes.
