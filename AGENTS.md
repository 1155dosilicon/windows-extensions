# Monitores de CPU e GPU para Windows: guia para agentes

Dois programas de bandeja em **C17 puro + Win32**, compilados com **MSVC**, sem dependências além das DLLs do sistema: `gpu-monitor.exe` (GPUs AMD) e `cpu-monitor.exe`. Cada um desenha um cilindro de uso no ícone da bandeja e mostra um popup com os detalhes. A interface fica em `src/common/mon.c`, e cada monitor só fornece as leituras. Só Windows 10 1703+/11 x64.

Textos para o usuário, comentários e docs ficam em **pt-BR**. O README é a documentação para o usuário; este arquivo é para quem mexe no código.

## Comandos

```powershell
.\build.bat                                   # compila em build\ e monta dist\Monitores-<VERSION>\ + .zip
.\build\cpu-monitor.exe --dump | Out-Host     # 2 amostras de 1 s + dados brutos, sem bandeja
.\build\gpu-monitor.exe --dump | Out-Host     # (cpu: rode elevado para incluir os MSRs)
.\dist\Monitores-<VERSION>\Instalar.cmd       # instala de verdade (substitui a instalação do usuário)
```

O `build.bat` acha o MSVC pelo `vswhere`, então não precisa de um "Developer Prompt". Não existem testes automatizados: o `--dump` é o teste.

**Antes de dar uma tarefa por concluída:**

1. `.\build.bat` termina com `OK` e **sem nenhum warning** (`/W4`; hoje compila limpo).
2. Rodou o `--dump` do monitor que mudou e conferiu se os valores fazem sentido.
3. Se mexeu na bandeja, no popup ou no menu: instalou pelo pacote e olhou o ícone de verdade.
4. Se mexeu em `installer/`: testou o ciclo inteiro. Isso inclui instalar pelo pacote, desinstalar pelo `UninstallString` registrado (é o que **Configurações → Aplicativos** executa) e conferir que a pasta, o `Run` e a chave `Uninstall` sumiram:

   ```powershell
   $k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\1155dosilicon.monitores'
   cmd /c (Get-ItemProperty $k).UninstallString
   ```

## Mapa do código

| Arquivo | O que tem |
|---|---|
| `src/common/mon.h` | O contrato entre o núcleo e os monitores: `MonDesc`, `MonState`, `Field` |
| `src/common/mon.c` | Ícone (cilindro desenhado em ARGB com supersampling), bandeja, tooltip, popup (layout por DPI, tema claro/escuro), menu, preferências no registro, autostart, `--dump`, laço de mensagens |
| `src/cpu-monitor/cpu.c` | `MonDesc` da CPU: topologia, uso por processador lógico (`NtQuerySystemInformation`), PDH (`% Processor Performance`/`Utility`), memória, leitura dos MSRs, autoelevação |
| `src/cpu-monitor/msr.c` | Carrega o `PawnIOLib.dll`, carrega o `IntelMSR.bin` (precisa estar ao lado do `.exe`), `msr_read()` fixando a afinidade no processador lógico |
| `src/gpu-monitor/gpu.c` | `MonDesc` da GPU: acha a placa AMD (DXGI), uso por motor (`D3DKMTQueryStatistics`), VRAM (PDH filtrado por LUID), redetecção depois de reinstalar o driver |
| `src/gpu-monitor/adl.c` | AMD Display Library carregada em tempo de execução (`atiadlxx.dll`), com as estruturas do SDK redeclaradas. Overdrive N com fallback para Overdrive 5. |
| `installer/` | Vai inteiro para o pacote. `install.ps1` instala de `$PSScriptRoot`; `uninstall.ps1` também é copiado para a pasta instalada. |
| `build.bat` | Compilação e montagem do pacote. A lista de arquivos do pacote está aqui. |
| `.github/workflows/build.yml` | CI: compila em `windows-latest`; em tag `v*`, publica a versão |

### Como um monitor funciona

`wWinMain` monta um `MonDesc` e chama `mon_run()`. O núcleo faz o seguinte:

1. `init()`: retorna 1 se está pronto. Se retorna 0 (por exemplo, sem placa AMD), o ícone mostra `notFound` e o núcleo tenta de novo a cada 10 s.
2. A cada `UpdateInterval` segundos, chama `sample(dt, &st)` com o `dt` real medido por `QueryPerformanceCounter`. O monitor preenche `MonState`:
   - `usage` (0..100, ou `< 0` se desconhecido): é o que enche o cilindro;
   - `title`: a primeira linha do popup;
   - `tip`: o tooltip, até 127 caracteres;
   - `lines`: linhas `"Rótulo\tValor\n"`, num buffer de 4096 `wchar_t`. Use `appendf()`, que trunca com segurança. Rótulo com espaços à esquerda é uma sublinha indentada.
   - `bars`/`nbars`/`barsLabel`: as barras no pé do popup (máximo de `MON_MAX_BARS` = 64).
3. `dump(out)` (opcional) imprime os dados brutos no `--dump`. `shutdown()` libera tudo.

**`Field`** é como todo sensor deve ser guardado. Chame `field_set(&f, ok, valor)` a cada amostra e formate com `fmt_field()`. Ele implementa a regra que aparece para o usuário:

- nunca funcionou → `N/A`;
- falhou 3 vezes seguidas → `—`;
- falhou 1 ou 2 vezes → mantém o último valor.

Não reinvente isso no monitor.

## Regras (cada uma protege algo que já funciona)

- **Medição exata, sem filtro.** Valores são Δcontador / Δt do intervalo, com o `dt` recebido em `sample()`. Nada de média móvel, suavização ou `GetTickCount`. Se um contador acumulado der volta (RAPL tem 32 bits), trate a volta como em `rapl_delta()`.
- **Sem dependências novas.** Os binários usam `/MT` (CRT estática) e só linkam bibliotecas do sistema (veja `LIBS` no `build.bat`). DLLs de fabricante (ADL, PawnIO) são **carregadas em tempo de execução** com `LoadLibrary`/`GetProcAddress` e podem faltar: o monitor tem que funcionar sem elas e mostrar `N/A`.
- **Nomes que não podem mudar**, porque instalações existentes dependem deles:
  - `HKCU\Software\1155dosilicon\<appId>` (preferências);
  - os valores `1155dosilicon.<appId>` em `HKCU\…\CurrentVersion\Run`;
  - a chave `…\Uninstall\1155dosilicon.monitores`;
  - a pasta `%LOCALAPPDATA%\Programs\1155dosilicon`;
  - os nomes `gpu-monitor.exe`/`cpu-monitor.exe`;
  - o mutex `Local\1155dosilicon.<appId>`, que impede duas instâncias.

  O Windows também associa a posição do ícone na bandeja (`NotifyIconSettings`) ao caminho do `.exe`. Se algum desses nomes precisar mudar, o `install.ps1` tem que migrar o antigo.
- **O `cpu-monitor` pode rodar elevado** (quando o PawnIO está instalado, ele se reabre com `runas` e `--no-elevate`). Por isso a janela libera mensagens do Explorer com `ChangeWindowMessageFilterEx`. Toda mensagem nova que venha de um processo não elevado precisa entrar nesse filtro. Os scripts encerram o processo com `taskkill` elevado quando o `Stop-Process` falha: mantenha isso.
- **MSRs só por leitura**, e só os que o módulo `IntelMSR.bin` permite (é uma lista fixa do PawnIO.Modules 0.2.11). Para ler um MSR novo, confirme que o módulo o aceita (senão `msr_read` falha e o campo fica `N/A`). Nunca escreva em MSR. Toda leitura MSR fica atrás de `msr_ready()`, e o caminho sem PawnIO precisa continuar completo.
- **GPU = AMD.** A placa é a primeira com `VendorId 0x1002`. Suportar outra marca é um monitor novo ou um backend novo em `gpu.c`, não um `if` espalhado. Os dados genéricos (D3DKMT, PDH, DXGI) já servem para qualquer marca; só os sensores do ADL são da AMD.
- **Limites fixos:** 64 processadores lógicos (`MAXCPU`) e 64 motores de GPU (`MAX_NODES`). Não leia além desses limites.
- **Interface só no núcleo.** Monitores não criam janelas nem ícones: tudo passa por `MonState`. Escalone tamanhos com o DPI (macro `SC()` em `mon.c`) e respeite o tema claro/escuro (`light_theme()`).
- **Codificação:**
  - `.c`/`.h` em UTF-8 sem BOM (o `build.bat` compila com `/utf-8`), com literais `L"..."`;
  - `.ps1` em **UTF-8 com BOM**, senão o Windows PowerShell 5.1 estraga os acentos;
  - `.cmd`/`.bat` só em ASCII (sem acentos).
- **Instalador por usuário.** Nada de `HKLM`, `Program Files` nem admin obrigatório. O `uninstall.ps1` tem que funcionar rodando de dentro da própria pasta que ele apaga (por isso faz `Set-Location $env:TEMP`). Arquivo novo no pacote precisa entrar em três lugares: no `build.bat` (cópia para `dist`), no `$files` do `install.ps1` e, se for executável, nas listas de processos dos dois scripts.

### Adicionar um sensor

1. Acrescente um `Field` na struct de estado do monitor (`C` em `cpu.c`, `G` em `gpu.c`).
2. Leia o sensor em `sample()` e chame `field_set()` em **toda** amostra, com sucesso ou falha.
3. Formate com `fmt_field()` e acrescente com `appendf()` em `st->lines`.
4. Inclua o valor bruto no `dump()`.
5. Documente em "Como é medido" no README: de onde vem o valor e a fórmula.

### Adicionar um monitor novo

1. Crie `src/<nome>-monitor/` com um `MonDesc` e um `wWinMain` como os existentes.
2. Acrescente uma linha `cl` no `build.bat` e a cópia do `.exe` para o pacote.
3. Atualize o `$files` e o laço de autostart do `install.ps1`, e as listas de processos do `install.ps1` e do `uninstall.ps1`.
4. Atualize o README (tabela de compatibilidade e "Como é medido").

## Git e versões

- Faça commits pequenos, com mensagem em pt-BR no imperativo ("corrige leitura de VRAM em placas sem LUID").
- `build/` e `dist/` são gerados e ficam fora do git.
- O CI (`.github/workflows/build.yml`) compila cada push e PR. Ele precisa ficar verde.

### Publicar uma versão

1. Atualize o `VERSION` (SemVer: correção → patch, sensor ou opção nova → minor, quebra de compatibilidade → major).
2. Escreva a seção `## [X.Y.Z] - AAAA-MM-DD` no topo do `CHANGELOG.md`. O CI usa essa seção como texto da versão.
3. Rode `.\build.bat` e teste o pacote localmente.
4. Faça commit, crie a tag e envie:

   ```powershell
   git tag vX.Y.Z
   git push origin main vX.Y.Z
   ```

5. O CI confere se a tag bate com o `VERSION`, compila e publica a versão com `Monitores-X.Y.Z.zip` anexado. Acompanhe com `gh run watch`.
