# Monitores de CPU, GPU, RAM, disco e rede para Windows: guia para agentes

Cinco programas de bandeja em **C17 puro + Win32**, compilados com **MSVC**, sem dependências além das DLLs do sistema: `gpu-monitor.exe` (GPUs AMD e NVIDIA), `cpu-monitor.exe`, `ram-monitor.exe`, `disk-monitor.exe` e `net-monitor.exe`. Cada um desenha um cilindro de uso no ícone da bandeja e mostra um popup com os detalhes. A interface fica em `src/common/mon.c`, e cada monitor só fornece as leituras. Só Windows 10 1703+/11 x64.

Textos para o usuário, comentários e docs ficam em **pt-BR**. O README é a documentação para o usuário; este arquivo é para quem mexe no código.

## Comandos

```powershell
.\build.bat                                   # compila em build\ e monta dist\Monitores-<VERSION>\ + .zip
.\build-anvil.bat                             # o mesmo com o Clang do Anvil (llvm-mingw), sem Visual Studio
.\build\cpu-monitor.exe --dump | Out-Host     # 2 amostras de 1 s + dados brutos, sem bandeja
.\build\gpu-monitor.exe --dump | Out-Host     # (cpu: MSRs com o PawnIO; versões antigas dele pedem elevação)
.\build\disk-monitor.exe --dump | Out-Host    # idem para ram-monitor e net-monitor
.\dist\Monitores-<VERSION>\Instalar.cmd       # instala de verdade (substitui a instalação do usuário)
```

O `build.bat` acha o MSVC pelo `vswhere`, então não precisa de um "Developer Prompt". O `build-anvil.bat` compila com o Clang do Anvil (`-Wall -Wextra`, CRT UCRT estática) e chama `build.bat --so-pacote` para montar o pacote, então a lista de arquivos do pacote continua só no `build.bat`. Os dois compiladores têm que terminar sem warning. Os headers do mingw-w64 não têm tudo o que o Windows SDK tem: o que faltar é declarado no próprio código, como o `src/gpu-monitor/d3dkmt.h` (D3DKMT, com o tamanho de cada estrutura conferido por `_Static_assert`). Não existem testes automatizados: o `--dump` é o teste.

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
| `src/common/mon.h` | O contrato entre o núcleo e os monitores: `MonDesc`, `MonState`, `Field`, `MonIcon` |
| `src/common/symbol.h` | Desenho vetorial (supersampling 4×4) dos símbolos de CPU, GPU, RAM, disco e rede para a faixa da barra de tarefas |
| `src/common/cylinder.h` | Desenho do cilindro em ARGB (usado pelo modo cilindro em `mon.c` e pelo `mkicon.c`) |
| `src/common/mkicon.c` | Gerador de build (não vai para o pacote): cria o `.ico` de cilindro colorido embutido em cada `.exe` |
| `src/common/app.rc` | Recurso Win32 que embute o `.ico` gerado como ícone `1` do executável |
| `src/common/mon.c` | Faixa na barra de tarefas (`UpdateLayeredWindow` com símbolo vetorial + `%` em Segoe UI Variable (Segoe UI no Windows 10, por `ui_face()`; o popup usa a mesma), alinhamento coordenado entre os 5 monitores, que também releem `IconMode` e `StripSide` no aviso `StripSync`, ocultação em tela cheia), modo bandeja (cilindro/percentual), tooltip, popup (layout por DPI, tema claro/escuro), menu, preferências no registro, autostart, `--dump`, laço de mensagens |
| `src/cpu-monitor/cpu.c` | `MonDesc` da CPU: topologia, uso por processador lógico (`NtQuerySystemInformation`), PDH (`% Processor Performance`/`Utility`), memória, leitura dos MSRs, autoelevação |
| `src/cpu-monitor/msr.c` | Carrega o `PawnIOLib.dll`, carrega o `IntelMSR.bin` (precisa estar ao lado do `.exe`), `msr_read()`/`msr_read_n()` fixando a afinidade no processador lógico (`msr_read_n` lê vários MSRs do mesmo processador com uma troca de afinidade só) |
| `src/gpu-monitor/gpu.c` | `MonDesc` da GPU: acha a placa (DXGI, primeira com backend em `BACKENDS[]`), uso por motor (`D3DKMTQueryStatistics`), VRAM (PDH filtrado por LUID), redetecção depois de reinstalar o driver. Os sensores passam pelo `GpuSensors` do fabricante. |
| `src/gpu-monitor/sensors.h` | `GpuId` (LUID e IDs PCI vindos do DXGI) e `GpuSensors`, a interface que cada backend de fabricante implementa |
| `src/gpu-monitor/adl.c` | Backend AMD (`adl_sensors`): AMD Display Library carregada em tempo de execução (`atiadlxx.dll`), com as estruturas do SDK redeclaradas. Overdrive N com fallback para Overdrive 5. |
| `src/gpu-monitor/nv.c` | Backend NVIDIA (`nv_sensors`): NVML (`nvml.dll`, em `System32` ou `NVSMI` nos drivers antigos) com fallback para NVAPI (`nvapi64.dll`, funções por `nvapi_QueryInterface` + IDs do `nvapi_interface.h`). Estruturas redeclaradas dos SDKs públicos. Casa a placa pelo LUID ou pelos IDs PCI (NVAPI) e pelo barramento (NVML). |
| `src/ram-monitor/ram.c` | `MonDesc` da RAM: `GlobalMemoryStatusEx`, contadores `Memory` do PDH (em espera, modificada, livre, paginação), `GetPerformanceInfo` (confirmada, pools), módulos pelo SMBIOS tipo 17 |
| `src/disk-monitor/disk.c` | `MonDesc` do disco: `\\.\PhysicalDriveN` aberto com acesso 0 a cada amostra, `IOCTL_DISK_PERFORMANCE` (tempo ativo, bytes, resposta), descrição por `IOCTL_STORAGE_QUERY_PROPERTY`, letras ligadas ao disco por `IOCTL_STORAGE_GET_DEVICE_NUMBER`. Uma barra por disco, com o número do disco como rótulo. |
| `src/net-monitor/net.c` | `MonDesc` da rede: lista de adaptadores por `GetIfTable2Ex` sem estatísticas (só `HardwareInterface`, sem filtro/loopback), relida quando `NotifyIpInterfaceChange` avisa; contadores por `GetIfEntry2` de cada adaptador físico, casado pelo `NET_LUID`; IPv4 por `GetUnicastIpAddressTable`, relido quando `NotifyUnicastIpAddressChange` avisa |
| `installer/` | Vai inteiro para o pacote. `install.ps1` instala de `$PSScriptRoot`; `uninstall.ps1` também é copiado para a pasta instalada. |
| `src/gpu-monitor/d3dkmt.h` | D3DKMT: no MSVC inclui o `<d3dkmthk.h>` do SDK; no mingw-w64 declara só o que o `gpu.c` usa, no layout x64 do SDK |
| `build.bat` | Compilação com o MSVC e montagem do pacote. A lista de arquivos do pacote está aqui. |
| `build-anvil.bat` | Compilação com o Clang do Anvil; monta o pacote chamando `build.bat --so-pacote` |
| `.github/workflows/build.yml` | CI: compila em `windows-latest`; em tag `v*`, publica a versão |

### Como um monitor funciona

`wWinMain` monta um `MonDesc` e chama `mon_run()`. O núcleo faz o seguinte:

1. `init()`: retorna 1 se está pronto. Se retorna 0 (por exemplo, sem placa AMD nem NVIDIA), o ícone mostra `notFound` e o núcleo tenta de novo a cada 10 s.
2. A cada `UpdateInterval` segundos, chama `sample(dt, &st)` com o `dt` real medido por `QueryPerformanceCounter`. O monitor preenche `MonState`:
   - `usage` (0..100, ou `< 0` se desconhecido): é o que enche o cilindro;
   - `title`: a primeira linha do popup;
   - `tip`: o tooltip, até 127 caracteres;
   - `lines`: linhas `"Rótulo\tValor\n"`, num buffer de 4096 `wchar_t`. Use `appendf()`, que trunca com segurança. Rótulo com espaços à esquerda é uma sublinha indentada. Números vão no formato pt-BR (vírgula decimal, espaço antes da unidade): `fmt_bytes()` e `fmt_field()` já fazem isso, e `fmt_comma()` serve para texto montado à mão. Duas marcas opcionais (`mon.h`), usadas por todos os monitores para agrupar o popup:
     - `MON_SECTION L"Título\tDetalhe\n"` abre uma seção: título em semibold, detalhe em cinza à direita e espaço antes;
     - `L"Rótulo\t" MON_METER L"42" MON_METER L"Texto\n"` desenha uma barra horizontal de 0 a 100 na ponta direita da linha (a partir de 90 fica vermelha, ou laranja quando a cor do monitor já é vermelha, por `alert_color()`). O texto fica na coluna dos outros valores.

     O `--dump` mostra a seção como `## Título` e a barra como `[42%]`.
   - `bars`/`nbars`/`barsLabel`: as barras no pé do popup (máximo de `MON_MAX_BARS` = 64). `barNames[i]` é opcional: vazio, a barra mostra o índice `i`.
3. `dump(out)` (opcional) imprime os dados brutos no `--dump`. `shutdown()` libera tudo.

**`Field`** é como todo sensor deve ser guardado. Chame `field_set(&f, ok, valor)` a cada amostra e formate com `fmt_field()`. Ele implementa a regra que aparece para o usuário:

- nunca funcionou → `N/A`;
- falhou 3 vezes seguidas → `—`;
- falhou 1 ou 2 vezes → mantém o último valor.

Não reinvente isso no monitor.

## Regras (cada uma protege algo que já funciona)

- **Medição exata, sem filtro.** Valores são Δcontador / Δt do intervalo, com o `dt` recebido em `sample()`. Nada de média móvel, suavização ou `GetTickCount`. Se um contador acumulado der volta (RAPL tem 32 bits), trate a volta como em `rapl_delta()`.
- **Custo por amostra.** Quase todo o tempo vai para chamadas ao sistema, aos drivers e ao Explorer, não para o nosso código (flags de compilação não mudam nada que dê para medir). Medido no Xeon E3-1270 V2: cada `D3DKMTQueryStatistics` de motor custa ~370 µs no driver AMD, cada chamada ADL de 400 a 700 µs, e cada ícone novo na bandeja ~2 ms de CPU no Explorer (tooltip novo: ~0,6 a 0,9 ms), mesmo quando a imagem ou o texto são iguais aos de antes. Para comparar versões, meça alternando (nova, antiga, nova) com os mesmos ícones visíveis na barra: o consumo do Explorer varia ao longo do tempo, e ícone na área oculta custa bem menos. Por isso: não chame a mesma função de driver duas vezes na mesma amostra (no `GpuSensors`, leia uma vez em `refresh()`), não consulte de novo o que só muda com aviso do Windows, e não reenvie à bandeja ícone ou tooltip iguais. Pelo mesmo motivo o cilindro anda de 1 em 1% (no ícone de 16 px, 0,1 px de líquido): sem o degrau, quase toda amostra gerava um ícone novo. Isso é só a resolução do desenho, como no modo percentual; os valores continuam exatos no popup e no tooltip.
- **Sem dependências novas.** Os binários usam `/MT` (CRT estática) e só linkam bibliotecas do sistema (veja `LIBS` no `build.bat`). DLLs de fabricante (ADL, NVML, NVAPI, PawnIO) são **carregadas em tempo de execução** com `LoadLibrary`/`GetProcAddress` e podem faltar: o monitor tem que funcionar sem elas e mostrar `N/A`.
- **Nomes que não podem mudar**, porque instalações existentes dependem deles:
  - `HKCU\Software\1155dosilicon\<appId>` (preferências);
  - os valores `1155dosilicon.<appId>` em `HKCU\…\CurrentVersion\Run`;
  - a chave `…\Uninstall\1155dosilicon.monitores`;
  - a pasta `%LOCALAPPDATA%\Programs\1155dosilicon`;
  - os nomes `gpu-monitor.exe`/`cpu-monitor.exe`;
  - o mutex `Local\1155dosilicon.<appId>`, que impede duas instâncias.

  O Windows também associa a posição do ícone na bandeja (`NotifyIconSettings`) ao caminho do `.exe`. Se algum desses nomes precisar mudar, o `install.ps1` tem que migrar o antigo.
- **O `cpu-monitor` pode rodar elevado.** Com o PawnIO 2.x (testado na 2.2.0) os MSRs abrem sem administrador e ele roda como usuário comum. Mas, se o `msr_open()` devolver `MSR_NO_ADMIN` (PawnIO antigo), ele se reabre com `runas` e `--no-elevate`. Por isso a janela libera mensagens do Explorer com `ChangeWindowMessageFilterEx`. Toda mensagem nova que venha de um processo não elevado precisa entrar nesse filtro. Os scripts encerram o processo com `taskkill` elevado quando o `Stop-Process` falha: mantenha isso.
- **MSRs só por leitura**, e só os que o módulo `IntelMSR.bin` permite (é uma lista fixa do PawnIO.Modules 0.2.11). Para ler um MSR novo, confirme que o módulo o aceita (senão `msr_read` falha e o campo fica `N/A`). Nunca escreva em MSR. Toda leitura MSR fica atrás de `msr_ready()`, e o caminho sem PawnIO precisa continuar completo.
- **GPU = AMD ou NVIDIA, por backend.** A placa é a primeira do DXGI cujo `VendorId` tem um `GpuSensors` em `BACKENDS[]` (`0x1002` → `adl_sensors`, `0x10DE` → `nv_sensors`). Suportar outra marca (Intel, por exemplo) é um backend novo que implementa `sensors.h` e entra nessa lista, não um `if` por fabricante espalhado no `gpu.c`. Os dados genéricos (D3DKMT, PDH, DXGI) já servem para qualquer marca. Num backend, leitura que a placa não tem retorna 0 (vira `N/A`); campo opcional da interface (`pstate`) pode ser `NULL`, e aí a linha nem aparece no popup. `refresh` também é opcional: o `gpu.c` o chama uma vez por amostra, antes das leituras (o ADL lê ali a estrutura de desempenho que dá clocks, atividade e PCIe).
- **NVIDIA: NVML primeiro, NVAPI de reserva.** As GeForce antigas (testado na GTX 550 Ti, driver 391.35) respondem "Not Supported" no NVML para clocks, uso, energia e PCIe, mas o NVAPI informa. Use só funções do NVAPI público (as do `nvapi_interface.h` do SDK aberto da NVIDIA) e confira a struct e a versão (`MAKE_NVAPI_VERSION`) no `nvapi.h` antes de chamar.
- **Limites fixos:** 64 processadores lógicos (`MAXCPU`), 64 motores de GPU (`MAX_NODES`), 32 discos físicos (`MAX_DISKS`), 32 adaptadores de rede (`MAX_IF`) e 32 módulos de memória (`MAX_MODULES`). Não leia além desses limites.
- **Disco: nunca deixe handle aberto.** O `disk-monitor` abre `\\.\PhysicalDriveN` e as letras com acesso 0 e fecha na mesma amostra: um handle parado impediria a remoção segura de discos USB. Só use IOCTLs `FILE_ANY_ACCESS`, que não precisam de administrador.
- **Rede: só adaptadores físicos.** Contar interfaces virtuais ou de filtro somaria o mesmo tráfego duas vezes.
- **Interface só no núcleo.** Monitores não criam janelas nem ícones: tudo passa por `MonState`. Escalone tamanhos com o DPI (macro `SC()` em `mon.c`) e respeite o tema claro/escuro (`light_theme()`).
- **Codificação:**
  - `.c`/`.h` em UTF-8 sem BOM (o `build.bat` compila com `/utf-8`), com literais `L"..."`;
  - `.ps1` em **UTF-8 com BOM**, senão o Windows PowerShell 5.1 estraga os acentos;
  - `.cmd`/`.bat` só em ASCII (sem acentos).
- **Instalador por usuário.** Nada de `HKLM`, `Program Files` nem admin obrigatório. O `uninstall.ps1` tem que funcionar rodando de dentro da própria pasta que ele apaga (por isso faz `Set-Location $env:TEMP`). Arquivo novo no pacote precisa entrar em três lugares: no `build.bat` (cópia para `dist`), no `$files` do `install.ps1` e, se for um monitor (`.exe`), na lista `$apps` dos dois scripts (ela alimenta os arquivos, o autostart e o encerramento dos processos).

### Adicionar um sensor

1. Acrescente um `Field` na struct de estado do monitor (`C` em `cpu.c`, `G` em `gpu.c`, `R` em `ram.c`, `K` em `disk.c`, `N` em `net.c`; nos dois últimos, por disco em `Disk` e por adaptador em `Iface`).
2. Leia o sensor em `sample()` e chame `field_set()` em **toda** amostra, com sucesso ou falha. Na GPU, sensor de fabricante entra como função nova em `GpuSensors` (`sensors.h`), implementada em todos os backends: retornar 0 já basta onde não existe. Se for opcional, aceite `NULL` no `gpu.c`, como o `pstate`.
3. Formate com `fmt_field()` e acrescente com `appendf()` em `st->lines`.
4. Inclua o valor bruto no `dump()`.
5. Documente em "Como é medido" no README: de onde vem o valor e a fórmula.

### Adicionar um monitor novo

1. Crie `src/<nome>-monitor/` com um `MonDesc` e um `wWinMain` como os existentes.
2. Acrescente o `call :mkres` (com a mesma cor de `DESC.accent`), a linha `cl` (linkando o `.res`) e a cópia do `.exe` no `build.bat`.
3. Acrescente o nome na lista `$apps` do `install.ps1` e do `uninstall.ps1`. Ela já cobre os arquivos copiados, o autostart e o encerramento dos processos. No `install.ps1`, ponha também o `label` do monitor em `$labels`: é o nome do ícone em Configurações → Barra de tarefas.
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
