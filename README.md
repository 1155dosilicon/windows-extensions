<div align="center">

<img src="assets/monitores.svg" alt="" width="96">

# 🖥️ Monitores para a barra do Windows

**Cinco monitores de hardware leves (~200 KB cada) em C puro e Win32 para a barra de tarefas e bandeja do Windows.**

CPU, GPU (AMD e NVIDIA), RAM, disco e rede direto na barra com popup detalhado ao vivo — sem `.NET`, sem Electron e sem dependências externas.

[![C17](https://img.shields.io/badge/C-C17%20%2B%20Win32-555555?logo=c)](https://github.com/1155dosilicon/windows-extensions)
[![Plataforma](https://img.shields.io/badge/plataforma-Windows%2010%2F11%20x64-0078D6)](https://github.com/1155dosilicon/windows-extensions)
[![Release](https://img.shields.io/github/v/release/1155dosilicon/windows-extensions?label=vers%C3%A3o&color=22c55e)](https://github.com/1155dosilicon/windows-extensions/releases/latest)

[**⬇️ Baixar**](https://github.com/1155dosilicon/windows-extensions/releases/latest) · [**🚀 Instalação**](#instala%C3%A7%C3%A3o) · [**⚙️ Compatibilidade**](#compatibilidade) · [**🔬 Como é medido**](#como-%C3%A9-medido)

<p>
  <img src="docs/img/barra.png" alt="Cinco monitores exibidos na barra de tarefas do Windows" width="460">
</p>

</div>

---

- **`cpu-monitor`** (azul): uso, frequência, temperatura, energia e tensão da CPU, e memória RAM.
- **`gpu-monitor`** (vermelho): uso por motor, VRAM, temperatura, clocks, ventoinha, energia e PCIe de **GPUs AMD e NVIDIA**.
- **`ram-monitor`** (roxo): memória em uso, disponível, em espera, livre e modificada, confirmada, pools, paginação, e tipo, velocidade e slots dos módulos.
- **`disk-monitor`** (verde): tempo ativo, leitura, gravação e tempo de resposta de cada disco físico, e espaço livre de cada unidade.
- **`net-monitor`** (amarelo): recebendo, enviando e uso do link de cada adaptador de rede, com velocidade do link e IPv4.

Foram feitos e testados com um **Xeon E3-1270 V2** (Ivy Bridge), uma **AMD Radeon E9173** (Polaris 12 "Lexa") e uma **NVIDIA GeForce GTX 550 Ti** (Fermi), mas funcionam com qualquer CPU e qualquer GPU AMD ou NVIDIA. RAM, disco e rede foram testados na mesma máquina: 4 módulos DDR3 1333, um RAID 0 Intel de HDs e um adaptador Wi-Fi USB TP-Link. Veja [Compatibilidade](#compatibilidade).

| Ação | O que acontece |
|---|---|
| Passar o mouse | Destaque suave na faixa da barra (ou tooltip com o resumo nos modos de bandeja) |
| Clique | Popup com todos os detalhes, atualizado ao vivo |
| Clique direito | Menu: intervalo de atualização, modo de exibição (faixa na barra com símbolo + %, cilindro ou percentual na bandeja; vale para os cinco monitores, ou só para um em **Só neste monitor**), posição na barra (esquerda ou direita), iniciar com o Windows, Gerenciador de Tarefas, sair |

<p align="center">
  <img src="docs/img/popup-cpu.png" alt="Popup do monitor de CPU" width="48%">
  <img src="docs/img/popup-gpu.png" alt="Popup do monitor de GPU" width="48%">
</p>
<p align="center">
  <img src="docs/img/popup-ram.png" alt="Popup do monitor de RAM" width="48%">
  <img src="docs/img/popup-disk.png" alt="Popup do monitor de Disco" width="48%">
</p>

Sensores que o hardware ou o driver não expõe aparecem como `N/A`. Uma leitura que falha três vezes seguidas aparece como `—`.

## Instalação

1. Baixe o `Monitores-<versão>.zip` da [última versão](https://github.com/1155dosilicon/windows-extensions/releases/latest).
2. Extraia o zip para qualquer pasta.
3. Dê dois cliques em **`Instalar.cmd`**.

Pronto: os cinco ícones aparecem na bandeja e passam a abrir junto com o Windows. Se não quiser algum deles, use **clique direito → Iniciar com o Windows** (desmarca) e **Sair**. Não precisa de administrador, porque a instalação é só para o seu usuário.

O instalador:

- copia os programas para `%LOCALAPPDATA%\Programs\1155dosilicon`;
- ativa o início automático (dá para desligar pelo clique direito no ícone);
- registra **"Monitores de CPU, GPU, RAM, disco e rede"** em **Configurações → Aplicativos → Aplicativos instalados**;
- tenta mostrar os ícones direto na barra. O Windows 11 costuma esconder ícones novos na área oculta (`^`). Se isso acontecer, arraste-os para a barra, ou ative-os em **Configurações → Personalização → Barra de tarefas → Outros ícones da bandeja do sistema**.

Para instalar sem o início automático, abra o PowerShell na pasta extraída e rode `.\install.ps1 -NoAutostart`.

Para **atualizar**, faça o mesmo com o zip da versão nova. O instalador fecha os monitores, substitui os arquivos e mantém suas preferências.

> Se o Windows mostrar "O Windows protegeu o computador" ao abrir o `Instalar.cmd`, clique em **Mais informações → Executar assim mesmo**. Isso acontece porque os arquivos não são assinados digitalmente. Para evitar o aviso, clique com o botão direito no zip, abra **Propriedades**, marque **Desbloquear** e só depois extraia.

### Sensores da CPU (opcional): PawnIO

Sem nada extra, o `cpu-monitor` mostra uso, frequência aproximada e memória. Para ter **temperatura, energia, frequência real por núcleo e tensão** em CPUs Intel, instale o [PawnIO](https://pawnio.eu), um driver aberto e assinado (o mesmo que o LibreHardwareMonitor usa). Depois, feche o `cpu-monitor` (clique direito → Sair) e abra de novo, ou reinicie o computador.

Com o PawnIO 2.x (testado na 2.2.0) os sensores funcionam sem administrador, e o `cpu-monitor` roda como usuário comum. Só se o PawnIO recusar o acesso, como nas versões antigas, o `cpu-monitor` se reabre como administrador sozinho, e aí o Windows pode pedir confirmação do UAC no logon. Se você recusar, ele continua funcionando sem esses sensores.

## Desinstalação

Vá em **Configurações → Aplicativos → Aplicativos instalados → Monitores de CPU, GPU, RAM, disco e rede → Desinstalar**, ou dê dois cliques em `Desinstalar.cmd` na pasta extraída.

Isso remove os programas, o início automático e a entrada em Aplicativos instalados. Suas preferências ficam salvas para uma reinstalação. Para apagar tudo, rode `.\uninstall.ps1 -Purge`.

## Preferências

Ficam no menu do clique direito e são salvas em `HKCU\Software\1155dosilicon\<app>`:

| Opção | Valor no registro | Padrão | Descrição |
|---|---|---|---|
| Atualização | `UpdateInterval` | `1` | Duração de cada intervalo medido (1, 2, 3, 5 ou 10 s) |
| Exibição | `IconMode` | `2` | `0` = cilindro (bandeja), `1` = percentual (bandeja), `2` = faixa na barra (`[símbolo] XX%`). O menu troca os cinco monitores juntos; **Só neste monitor** troca apenas o clicado |
| Posição na barra | `HKCU\Software\1155dosilicon\StripSide` | `1` | Compartilhada entre os cinco monitores: `0` = esquerda, `1` = direita (junto à bandeja) |
| Iniciar com o Windows | `HKCU\…\Run\1155dosilicon.<app>` | ligado | |

## Compatibilidade

| | Funciona | Observação |
|---|---|---|
| Windows | 10 1703+ e 11, x64 | |
| `gpu-monitor` | GPUs **AMD** com driver Adrenalin ou Pro, e GPUs **NVIDIA** com o driver GeForce/Studio/RTX | Usa a primeira placa AMD ou NVIDIA que o Windows listar (normalmente a do monitor principal). Sem nenhuma das duas, fica aguardando e mostra o aviso no ícone. Em GeForce antigas (Fermi e Kepler), energia e RPM da ventoinha costumam ficar `N/A`, porque o driver não os informa. |
| `cpu-monitor` | Qualquer CPU x64 | Uso, utilidade, frequência e memória. |
| `cpu-monitor` + PawnIO | CPUs **Intel** | Temperatura (DTS), energia (RAPL), APERF/MPERF e tensão (VID). Em AMD, esses campos ficam `N/A`. |
| `ram-monitor` | Qualquer PC | Tipo, velocidade e slots vêm do SMBIOS do firmware. Em máquinas virtuais costumam ficar `N/A`. |
| `disk-monitor` | Discos SATA, NVMe, USB, RAID | Até 32 discos físicos. Unidades de rede e de CD não entram. |
| `net-monitor` | Ethernet, Wi-Fi e outros adaptadores físicos | Adaptadores virtuais (VPN, Hyper-V) ficam de fora, para o tráfego não ser contado duas vezes. |

## Como é medido

Os valores são exatos dentro de cada intervalo, sem média móvel nem outro filtro. O Δt é medido no relógio monotônico (`QueryPerformanceCounter`).

### GPU (`gpu-monitor.exe`)

- **Uso:** o kernel gráfico do Windows (dxgkrnl) guarda, para cada motor da placa (3D, Compute, Copy, Video…), o tempo acumulado de execução em unidades de 100 ns (`D3DKMTQueryStatistics` → `RunningTime`). A cada intervalo, Δrunning / Δt dá a fração exata em que o motor trabalhou. É o mesmo princípio do `drm-engine-*` do fdinfo no Linux, só que já somado para todos os processos. O "Total" de uso é o motor mais ocupado, de qualquer tipo, o mesmo critério do Gerenciador de Tarefas (na Polaris os motores Compute não são do tipo 3D). Os motores internos do driver (High Priority, Timer, True Audio, Security) só aparecem no popup quando estão trabalhando.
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

### RAM (`ram-monitor.exe`)

- **Em uso:** total − disponível, de `GlobalMemoryStatusEx`. O cilindro é (em uso / total).
- **Disponível** = em espera + livre. **Em espera** (as três prioridades do standby), **livre** e **modificada** vêm dos contadores `Memory` do PDH.
- **Confirmada, cache do sistema e pools** vêm de `GetPerformanceInfo`.
- **Paginação:** `Pages Input/sec` e `Pages Output/sec` (páginas lidas e gravadas no disco por segundo no intervalo).
- **Hardware:** tabelas SMBIOS tipo 17 (`GetSystemFirmwareTable`), sem administrador. A velocidade é a configurada pelo firmware, e o "máx" é a nominal dos módulos, quando for maior.
- **Reservada (hardware):** memória instalada (`GetPhysicallyInstalledSystemMemory`) − memória visível ao Windows.

### Disco (`disk-monitor.exe`)

O gerenciador de partições do Windows mantém contadores acumulados por disco físico, lidos com `IOCTL_DISK_PERFORMANCE` (sem administrador; são os mesmos por trás do `PhysicalDisk` do PDH):

- **Ativo (tempo ativo):** 1 − Δtempo ocioso / Δinstante da consulta, os dois no relógio do próprio contador. O cilindro é o disco mais ocupado.
- **Leitura / gravação:** Δbytes / Δt.
- **Resposta (tempo de resposta):** Δ(tempo gasto em leituras e gravações) / Δ(número de operações). Sem operações no intervalo, é 0.
- **Tipo:** SSD ou HD pela penalidade de busca (`StorageDeviceSeekPenaltyProperty`), barramento e tamanho do disco.
- **Unidades:** cada letra é ligada ao disco pelo `IOCTL_STORAGE_GET_DEVICE_NUMBER`. O espaço livre vem de `GetDiskFreeSpaceEx`.

Os discos são abertos e fechados a cada amostra, então discos USB aparecem e somem sozinhos, e o programa não impede a remoção segura.

### Rede (`net-monitor.exe`)

- **Recebendo / enviando:** Δoctetos / Δt dos contadores de 64 bits de cada adaptador (`GetIfEntry2`), mostrados em bits/s (como a velocidade do link) e em bytes/s.
- **Uso do link:** o maior entre recebendo/link e enviando/link, em cada adaptador. O do adaptador mais ocupado é o que enche o cilindro. Num link de 1 Gbit/s, navegar normalmente fica perto de 0%: o cilindro só enche de verdade em downloads ou cópias grandes.
- **Desde que ligou:** octetos acumulados desde que o adaptador ligou (boot ou reconexão).
- Só entram interfaces de hardware (`HardwareInterface`), sem as de filtro e a de loopback. A lista de adaptadores e o IPv4 são relidos quando o Windows avisa que um adaptador ou endereço mudou (`NotifyIpInterfaceChange`, `NotifyUnicastIpAddressChange`).

## Compilar do código-fonte

Requisitos: Visual Studio 2022 Build Tools com a carga de trabalho **"Desenvolvimento para desktop com C++"** (inclui o Windows SDK).

```powershell
git clone https://github.com/1155dosilicon/windows-extensions.git
cd windows-extensions
.\build.bat
```

O `build.bat` encontra o MSVC sozinho (pelo `vswhere`) e gera:

| Saída | Conteúdo |
|---|---|
| `build\` | `gpu-monitor.exe`, `cpu-monitor.exe`, `ram-monitor.exe`, `disk-monitor.exe`, `net-monitor.exe`, `IntelMSR.bin` |
| `dist\Monitores-<versão>\` | O pacote de instalação, o mesmo publicado nas versões. Rode o `Instalar.cmd` de dentro dele. |
| `dist\Monitores-<versão>.zip` | O pacote compactado |

Para testar as leituras sem a bandeja (imprime duas amostras e os dados brutos):

```powershell
.\build\gpu-monitor.exe --dump | Out-Host
.\build\cpu-monitor.exe --dump | Out-Host      # MSRs: precisa do PawnIO (versões antigas: rode elevado)
.\build\ram-monitor.exe --dump | Out-Host
.\build\disk-monitor.exe --dump | Out-Host
.\build\net-monitor.exe --dump | Out-Host
```

O CI do GitHub compila a cada push. Uma tag `vX.Y.Z` publica a versão com o zip anexado (veja [AGENTS.md](AGENTS.md#publicar-uma-versão)).

### Estrutura

| Caminho | Conteúdo |
|---|---|
| `build.bat` | Compila e monta o pacote |
| `VERSION` | Versão do pacote |
| `src/common/mon.c` | Faixa na barra de tarefas, bandeja, tooltip, popup, menu, preferências, `--dump` (compartilhado) |
| `src/common/symbol.h` | Desenho vetorial (supersampling 4×4) dos símbolos de CPU, GPU, RAM, disco e rede na faixa da barra |
| `src/common/cylinder.h`, `mkicon.c`, `app.rc` | Desenho do cilindro e geração dos ícones `.ico` embutidos nos `.exe` durante o build |
| `src/gpu-monitor/gpu.c` | Detecção da placa (DXGI), uso por motor (D3DKMT), memória (PDH) |
| `src/gpu-monitor/sensors.h` | Interface dos backends de sensores (um por fabricante) |
| `src/gpu-monitor/adl.c` | Sensores AMD via AMD Display Library |
| `src/gpu-monitor/nv.c` | Sensores NVIDIA via NVML, com NVAPI de reserva |
| `src/cpu-monitor/cpu.c` | Uso por processador, frequência, memória, sensores MSR |
| `src/cpu-monitor/msr.c` | Acesso ao PawnIO + módulo IntelMSR |
| `src/ram-monitor/ram.c` | Memória (GlobalMemoryStatusEx, PDH, GetPerformanceInfo) e módulos (SMBIOS) |
| `src/disk-monitor/disk.c` | Discos físicos (IOCTL_DISK_PERFORMANCE) e unidades |
| `src/net-monitor/net.c` | Adaptadores de rede (GetIfTable2Ex, GetIfEntry2) |
| `third_party/IntelMSR/` | `IntelMSR.bin` (PawnIO.Modules 0.2.11, LGPL-2.1) e licença |
| `installer/` | `Instalar.cmd`, `Desinstalar.cmd`, `install.ps1`, `uninstall.ps1` (vão para o pacote) |
| `AGENTS.md` | Guia para agentes de IA e contribuidores mexerem no código |

## Licença

[GPL-2.0](LICENSE). O módulo `third_party/IntelMSR/IntelMSR.bin` é do projeto [PawnIO.Modules](https://github.com/namazso/PawnIO.Modules) e é distribuído sob a [LGPL-2.1](third_party/IntelMSR/COPYING).
