# Monitores de CPU e GPU para a bandeja do Windows

Dois programas pequenos (cerca de 170 KB cada), em C puro (Win32), que colocam na bandeja da barra de tarefas um cilindro vertical que enche conforme o uso. São o equivalente, no Windows, das extensões do GNOME [`cpu-monitor-gnome`](https://github.com/1155dosilicon/cpu-monitor-gnome) e [`gpu-monitor-gnome`](https://github.com/1155dosilicon/gpu-monitor-gnome).

- **`cpu-monitor`** (cilindro azul): uso, frequência, temperatura, energia e tensão da CPU, e memória RAM.
- **`gpu-monitor`** (cilindro vermelho): uso por motor, VRAM, temperatura, clocks, ventoinha, energia e PCIe de **GPUs AMD e NVIDIA**.

Foram feitos e testados com um **Xeon E3-1270 V2** (Ivy Bridge), uma **AMD Radeon E9173** (Polaris 12 "Lexa") e uma **NVIDIA GeForce GTX 550 Ti** (Fermi), mas funcionam com qualquer CPU e qualquer GPU AMD ou NVIDIA. Veja [Compatibilidade](#compatibilidade).

| Ação | O que acontece |
|---|---|
| Passar o mouse | Tooltip com uso, temperatura e memória |
| Clique | Popup com todos os detalhes, atualizado ao vivo |
| Clique direito | Menu: intervalo de atualização, modo do ícone (cilindro ou número), iniciar com o Windows, Gerenciador de Tarefas, sair |

```
GPU                                   CPU
Uso GPU             7%                Uso CPU          12%
  3D                7%                Utilidade        15%  (Gerenciador de Tarefas)
  Compute           0%                Frequência       3891 MHz  (base 3500 MHz)
  Copy              1%                  por núcleo     3900 3891 3880 3900 MHz
  Video Decode      0%                Temp             48 °C  (Tjmax 105 °C)
VRAM                512MiB / 2.0GiB     por núcleo     46 48 45 47 °C
Compartilhada       120MiB / 5.9GiB   Energia          pacote 25.3 W  núcleos 18.1 W
Temp                48 °C             Tensão (VID)     1.052 V
Clocks              núcleo 214 MHz …  Memória          5.2GiB / 11.9GiB (43%)
Ventoinha           0 RPM  (0%)       …
Energia             6.0 W             [barras de uso por processador lógico]
PCIe                x8  (máx x8)
Atividade (driver)  5%
```

Sensores que o hardware ou o driver não expõe aparecem como `N/A`. Uma leitura que falha três vezes seguidas aparece como `—`.

## Instalação

1. Baixe o `Monitores-<versão>.zip` da [última versão](https://github.com/1155dosilicon/cpu-gpu-monitor-windows/releases/latest).
2. Extraia o zip para qualquer pasta.
3. Dê dois cliques em **`Instalar.cmd`**.

Pronto: os dois ícones aparecem na bandeja e passam a abrir junto com o Windows. Não precisa de administrador, porque a instalação é só para o seu usuário.

O instalador:

- copia os programas para `%LOCALAPPDATA%\Programs\1155dosilicon`;
- ativa o início automático (dá para desligar pelo clique direito no ícone);
- registra **"Monitores de CPU e GPU"** em **Configurações → Aplicativos → Aplicativos instalados**;
- tenta mostrar os dois ícones direto na barra. O Windows 11 costuma esconder ícones novos na área oculta (`^`). Se isso acontecer, arraste-os para a barra, ou ative-os em **Configurações → Personalização → Barra de tarefas → Outros ícones da bandeja do sistema**.

Para instalar sem o início automático, abra o PowerShell na pasta extraída e rode `.\install.ps1 -NoAutostart`.

Para **atualizar**, faça o mesmo com o zip da versão nova. O instalador fecha os monitores, substitui os arquivos e mantém suas preferências.

> Se o Windows mostrar "O Windows protegeu o computador" ao abrir o `Instalar.cmd`, clique em **Mais informações → Executar assim mesmo**. Isso acontece porque os arquivos não são assinados digitalmente. Para evitar o aviso, clique com o botão direito no zip, abra **Propriedades**, marque **Desbloquear** e só depois extraia.

### Sensores da CPU (opcional): PawnIO

Sem nada extra, o `cpu-monitor` mostra uso, frequência aproximada e memória. Para ter **temperatura, energia, frequência real por núcleo e tensão** em CPUs Intel, instale o [PawnIO](https://pawnio.eu), um driver aberto e assinado (o mesmo que o LibreHardwareMonitor usa). Depois, feche o `cpu-monitor` (clique direito → Sair) e abra de novo, ou reinicie o computador.

Ler esses sensores exige administrador. Com o PawnIO instalado, o `cpu-monitor` se reabre elevado sozinho, e o Windows pode pedir confirmação do UAC no logon. Se você recusar, ele continua funcionando sem esses sensores.

## Desinstalação

Vá em **Configurações → Aplicativos → Aplicativos instalados → Monitores de CPU e GPU → Desinstalar**, ou dê dois cliques em `Desinstalar.cmd` na pasta extraída.

Isso remove os programas, o início automático e a entrada em Aplicativos instalados. Suas preferências ficam salvas para uma reinstalação. Para apagar tudo, rode `.\uninstall.ps1 -Purge`.

## Preferências

Ficam no menu do clique direito e são salvas em `HKCU\Software\1155dosilicon\<app>`:

| Opção | Valor no registro | Padrão | Descrição |
|---|---|---|---|
| Atualização | `UpdateInterval` | `1` | Duração de cada intervalo medido (1, 2, 3, 5 ou 10 s) |
| Ícone | `IconMode` | `0` | `0` = cilindro, `1` = percentual |
| Iniciar com o Windows | `HKCU\…\Run\1155dosilicon.<app>` | ligado | |

## Compatibilidade

| | Funciona | Observação |
|---|---|---|
| Windows | 10 1703+ e 11, x64 | |
| `gpu-monitor` | GPUs **AMD** com driver Adrenalin ou Pro, e GPUs **NVIDIA** com o driver GeForce/Studio/RTX | Usa a primeira placa AMD ou NVIDIA que o Windows listar (normalmente a do monitor principal). Sem nenhuma das duas, fica aguardando e mostra o aviso no ícone. Em GeForce antigas (Fermi e Kepler), energia e RPM da ventoinha costumam ficar `N/A`, porque o driver não os informa. |
| `cpu-monitor` | Qualquer CPU x64 | Uso, utilidade, frequência e memória. |
| `cpu-monitor` + PawnIO | CPUs **Intel** | Temperatura (DTS), energia (RAPL), APERF/MPERF e tensão (VID). Em AMD, esses campos ficam `N/A`. |

## Como é medido

Os valores são exatos dentro de cada intervalo, sem média móvel nem outro filtro. O Δt é medido no relógio monotônico (`QueryPerformanceCounter`).

### GPU (`gpu-monitor.exe`)

- **Uso:** o kernel gráfico do Windows (dxgkrnl) guarda, para cada motor da placa (3D, Compute, Copy, Video…), o tempo acumulado de execução em unidades de 100 ns (`D3DKMTQueryStatistics` → `RunningTime`). A cada intervalo, Δrunning / Δt dá a fração exata em que o motor trabalhou. É o mesmo princípio do `drm-engine-*` do fdinfo no Linux, só que já somado para todos os processos. O "Uso GPU" é o motor mais ocupado, de qualquer tipo, o mesmo critério do Gerenciador de Tarefas (na Polaris os motores Compute não são do tipo 3D). Os motores internos do driver (High Priority, Timer, True Audio, Security) só aparecem no popup quando estão trabalhando.
- **VRAM / compartilhada:** contadores `GPU Adapter Memory` do PDH (Dedicated/Shared Usage), filtrados pelo LUID da placa. Os totais vêm do DXGI.
- **Temperatura, clocks, ventoinha, energia, PCIe** vêm da biblioteca do fabricante, que acompanha o driver e é carregada em tempo de execução (não precisa de SDK para compilar):
  - **AMD:** AMD Display Library (`atiadlxx.dll`). A Polaris usa Overdrive N, e cada leitura cai para Overdrive 5 se a N falhar.
  - **NVIDIA:** NVML (`nvml.dll`, a biblioteca do `nvidia-smi`, em `System32` ou, nos drivers antigos, em `Program Files\NVIDIA Corporation\NVSMI`), com o NVAPI (`nvapi64.dll`) de reserva. Cada leitura tenta o NVML e, se ele não informar, cai para o NVAPI. Em GeForce antigas, o NVML só dá temperatura, ventoinha em % e estado de desempenho; clocks, PCIe e atividade vêm do NVAPI. A ventoinha mostra o % pedido pelo driver (NVML) e o RPM do tacômetro (NVAPI), quando existem. Energia só vem do NVML, que não a informa em GeForce antigas.
- **"Estado de desempenho"** (só NVIDIA): o P-state atual, de P0 (máximo) a P12 (repouso).
- **"Atividade (driver)"** é o percentual que o próprio driver informa (ADL na AMD; NVML ou NVAPI na NVIDIA). Ele fica no popup só para comparação com o valor medido.

A placa é a primeira do DXGI com `VendorId 0x1002` (AMD) ou `0x10DE` (NVIDIA). Se nenhuma for encontrada, o programa tenta de novo a cada 10 s. Se, com o programa rodando, nenhum motor responder por 3 amostras seguidas (driver reinstalado), a detecção é refeita.

### CPU (`cpu-monitor.exe`)

- **Uso:** `NtQuerySystemInformation(SystemProcessorPerformanceInformation)` dá os tempos acumulados de ocioso, kernel e usuário de cada processador lógico. Uso = 1 − Δocioso / (Δkernel + Δusuário).
- **Utilidade:** contador `% Processor Utility`, que é o número que o Gerenciador de Tarefas do Windows 11 mostra. Ele é escalado pela frequência, e por isso passa do "uso" quando há turbo.
- **Com o [PawnIO](https://github.com/namazso/PawnIO)**, o programa lê os MSRs da Intel pelo módulo `IntelMSR` (LGPL-2.1):
  - **Temperatura:** `IA32_PACKAGE_THERM_STATUS` e `IA32_THERM_STATUS` de cada núcleo, mais o Tjmax de `TEMPERATURE_TARGET`. É o sensor digital (DTS) dentro do processador.
  - **Energia:** RAPL (`PKG_ENERGY_STATUS` e `PP0_ENERGY_STATUS`), calculada como Δjoules / Δt.
  - **Frequência:** APERF/MPERF por núcleo, que é a frequência média efetiva enquanto o núcleo está ativo.
  - **Tensão:** VID de `IA32_PERF_STATUS`.
  - Se o APERF/MPERF não der leitura, a frequência cai para o contador do Windows (linha abaixo).
- **Sem o PawnIO**, a frequência vem de `% Processor Performance` × clock base, e temperatura e energia aparecem como `N/A`. As zonas térmicas do ACPI não são usadas: em muitas placas-mãe (inclusive na de teste, que mostra 27,8 °C fixos) elas não são temperatura real.

O módulo `IntelMSR` só permite **ler** uma lista fixa de registradores. Nada é escrito no processador.

## Compilar do código-fonte

Requisitos: Visual Studio 2022 Build Tools com a carga de trabalho **"Desenvolvimento para desktop com C++"** (inclui o Windows SDK).

```powershell
git clone https://github.com/1155dosilicon/cpu-gpu-monitor-windows.git
cd cpu-gpu-monitor-windows
.\build.bat
```

O `build.bat` encontra o MSVC sozinho (pelo `vswhere`) e gera:

| Saída | Conteúdo |
|---|---|
| `build\` | `gpu-monitor.exe`, `cpu-monitor.exe`, `IntelMSR.bin` |
| `dist\Monitores-<versão>\` | O pacote de instalação, o mesmo publicado nas versões. Rode o `Instalar.cmd` de dentro dele. |
| `dist\Monitores-<versão>.zip` | O pacote compactado |

Para testar as leituras sem a bandeja (imprime duas amostras e os dados brutos):

```powershell
.\build\gpu-monitor.exe --dump | Out-Host
.\build\cpu-monitor.exe --dump | Out-Host      # rode elevado para ver os MSRs
```

O CI do GitHub compila a cada push. Uma tag `vX.Y.Z` publica a versão com o zip anexado (veja [AGENTS.md](AGENTS.md#publicar-uma-versão)).

### Estrutura

| Caminho | Conteúdo |
|---|---|
| `build.bat` | Compila e monta o pacote |
| `VERSION` | Versão do pacote |
| `src/common/mon.c` | Ícone de cilindro, bandeja, tooltip, popup, menu, preferências, `--dump` (compartilhado) |
| `src/gpu-monitor/gpu.c` | Detecção da placa (DXGI), uso por motor (D3DKMT), memória (PDH) |
| `src/gpu-monitor/sensors.h` | Interface dos backends de sensores (um por fabricante) |
| `src/gpu-monitor/adl.c` | Sensores AMD via AMD Display Library |
| `src/gpu-monitor/nv.c` | Sensores NVIDIA via NVML, com NVAPI de reserva |
| `src/cpu-monitor/cpu.c` | Uso por processador, frequência, memória, sensores MSR |
| `src/cpu-monitor/msr.c` | Acesso ao PawnIO + módulo IntelMSR |
| `third_party/IntelMSR/` | `IntelMSR.bin` (PawnIO.Modules 0.2.11, LGPL-2.1) e licença |
| `installer/` | `Instalar.cmd`, `Desinstalar.cmd`, `install.ps1`, `uninstall.ps1` (vão para o pacote) |
| `AGENTS.md` | Guia para agentes de IA e contribuidores mexerem no código |

## Licença

[GPL-2.0](LICENSE). O módulo `third_party/IntelMSR/IntelMSR.bin` é do projeto [PawnIO.Modules](https://github.com/namazso/PawnIO.Modules) e é distribuído sob a [LGPL-2.1](third_party/IntelMSR/COPYING).
