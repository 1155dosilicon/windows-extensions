# Changelog

Formato baseado em [Keep a Changelog](https://keepachangelog.com/pt-BR/1.1.0/); versões seguem [SemVer](https://semver.org/lang/pt-BR/).

## [1.5.1] - 2026-12-22

- O menu **Exibição** agora troca os cinco monitores de uma vez. Antes ele só mudava o monitor clicado, e os outros continuavam na área oculta da bandeja. Para mudar apenas um, use **Exibição → Só neste monitor**.
- O percentual da **Faixa na barra** fica encostado no símbolo do próprio monitor. Alinhado à direita, um valor como `5%` parecia ser do monitor vizinho. O `%` só muda de lugar quando muda a quantidade de algarismos.
- Se o Windows recusar o ícone da bandeja, o monitor tenta de novo na próxima leitura, em vez de sumir.
- Para quem desenvolve: o `build-anvil.bat` compila tudo com o Clang do Anvil, sem Visual Studio.

## [1.5.0] - 2026-12-21

- Popups reorganizados nos cinco monitores, para ficarem mais fáceis de ler:
  - informações agrupadas em seções com título em destaque e detalhe à direita (por exemplo `4 núcleos · 8 threads`);
  - os valores principais ganham uma barra horizontal, que fica vermelha a partir de 90% (laranja na GPU, que já é vermelha);
  - números no formato brasileiro (`442,1 GiB`, `0 B/s`, `0,3 ms`), também nos tooltips.
- **CPU:** seções Processador, Temperatura e energia e Sistema. Barras em uso, temperatura (até o Tjmax) e memória. O "Ativo há" virou "Ligado há", sem os segundos.
- **GPU:** seções Uso (total e cada motor com barra), Memória (VRAM e compartilhada com barra) e Sensores.
- **RAM:** seções Uso, Sistema e Hardware (tipo e velocidade no título da seção), com barras em uso e memória confirmada.
- **Disco:** um bloco por disco, com modelo e tipo (`HD · RAID · 465,8 GiB`) no título. Barras no tempo ativo e no espaço usado de cada letra. Saem o resumo do topo e as barras do rodapé, que repetiam o que já está em cada disco.
- **Rede:** um bloco por adaptador conectado, com o uso do link de cada um (antes só o do mais ocupado). Adaptadores desconectados ganham uma seção com o nome de cada um.
- Para quem desenvolve: o popup aceita seções e barras horizontais (`MON_SECTION` e `MON_METER` em `mon.h`), e `fmt_bytes()`/`fmt_field()` formatam no padrão pt-BR.

## [1.4.0] - 2026-12-21

- Nova fonte: a **Faixa na barra** e o popup trocam a `Consolas` pela **Segoe UI Variable**, a mesma do relógio e da barra do Windows 11:
  - números da faixa e valores do popup em `Segoe UI Variable Text`, título do popup em `Segoe UI Variable Text Semibold` e textos pequenos em `Segoe UI Variable Small`;
  - no Windows 10, que não tem a Segoe UI Variable, os monitores usam a `Segoe UI`.
- O percentual da faixa agora fica alinhado à direita: os algarismos da nova fonte têm larguras diferentes, e assim o `%` não se mexe quando o valor muda.

## [1.3.0] - 2026-12-01

- Novo modo padrão **Faixa na barra** (`[símbolo] XX%`), exibido diretamente na barra de tarefas com fundo transparente, destaque suave ao passar o mouse e fonte monoespaçada (`Consolas`) de largura fixa para não tremer conforme o valor muda:
  - cada monitor tem um símbolo vetorial próprio desenhado em código com supersampling 4×4 e contraste ajustado para temas claro e escuro: **CPU** (chip quadrado azul), **GPU** (chip horizontal vermelho), **RAM** (pente de memória roxo), **Disco** (cilindro alongado verde) e **Rede** (setas `↑↓` amarelas);
  - os cinco monitores coordenam o alinhamento entre si (mesmo com o `cpu-monitor` elevado) e somem automaticamente em jogos ou vídeos em tela cheia e quando a barra está recolhida;
  - no modo faixa o ícone da bandeja é removido, evitando chamadas ao `explorer.exe` a cada segundo;
  - nova opção **Posição na barra** no clique direito (**Direita — junto à bandeja**, padrão, ou **Esquerda**), compartilhada entre os cinco monitores (`HKCU\Software\1155dosilicon\StripSide`).
- Os modos anteriores (**Cilindro** e **Percentual** na bandeja) continuam disponíveis no submenu **Exibição** do clique direito.

## [1.2.1] - 2026-11-25

- Os cinco executáveis agora trazem o próprio ícone de cilindro colorido embutido (16, 20, 24, 32, 48 e 256 px, com contorno cinza visível em temas claros e escuros), gerado em tempo de compilação a partir do mesmo desenhador da bandeja (`src/common/cylinder.h` + `mkicon.c`). Isso elimina o ícone genérico de `.exe` e a inconsistência no Gerenciador de Tarefas e no Explorer.
- Cada monitor passa a registrar classes de janela próprias (`1155dosilicon.<appId>`) e a carregar o ícone embutido nas janelas.
- Paleta de cores dos cilindros ajustada para maior contraste em 16×16 px: CPU azul (`#0040FF`), GPU vermelho (`#FF0303`), RAM roxo (`#A900FF`), disco verde (`#00FF05`) e rede amarelo (`#E1F207`).

## [1.2.0] - 2026-11-23

- Três monitores novos, no mesmo estilo dos atuais:
  - `ram-monitor` (roxo): em uso, disponível, em espera, livre, modificada, confirmada, pools, paginação, e tipo, velocidade e slots dos módulos (SMBIOS).
  - `disk-monitor` (verde): tempo ativo, leitura, gravação e tempo de resposta por disco físico, e espaço livre por unidade. O cilindro é o disco mais ocupado.
  - `net-monitor` (laranja): recebendo, enviando e uso do link por adaptador físico, com velocidade do link e IPv4. O cilindro é o % do link no adaptador mais ocupado.
- O instalador e o desinstalador cuidam dos cinco programas, e a entrada em Aplicativos instalados passa a se chamar "Monitores de CPU, GPU, RAM, disco e rede".
- As barras do popup podem ter rótulo próprio (o disco mostra o número do disco).
- Em **Configurações → Personalização → Barra de tarefas → Outros ícones da bandeja do sistema**, cada ícone aparece com o nome do monitor. Antes aparecia a mensagem de falha da inicialização ("nova tentativa em 10 s"), que o Windows guarda do primeiro aparecimento do ícone; o instalador corrige isso também em quem já tinha instalado.
- Os monitores gastam menos CPU, e fazem o Explorer gastar menos:
  - o ícone da bandeja só é recriado e reenviado quando a imagem muda, e o tooltip só quando o texto muda (cada ícone novo custa ~2 ms de CPU no Explorer);
  - o cilindro anda de 1 em 1%, como o número do modo percentual (0,1 px no ícone de 16 px), o que corta pela metade os ícones novos;
  - o `net-monitor` lê só os contadores dos adaptadores físicos (antes pedia as estatísticas de todas as interfaces a cada amostra);
  - o `gpu-monitor` faz uma leitura de desempenho do ADL por amostra, onde fazia três;
  - o `cpu-monitor` lê os MSRs de cada núcleo numa ida só (uma troca de afinidade por núcleo, não por registrador).

  Medido num Xeon E3-1270 V2, com atualização a cada 1 s, em ms de CPU por segundo: `gpu-monitor` de 13,1 para 10,0; `cpu-monitor` (com PawnIO) de 2,1 para 0,95; RAM, disco e rede de 1,8–2,6 para 0,35–0,7; Explorer de 18,6 para 11,5. Somando os cinco e o Explorer, de 40 para 24 ms.
- O repositório passa a se chamar `windows-extensions` (antes `cpu-gpu-monitor-windows`). Os nomes que as instalações usam (pasta, registro, `.exe`) não mudam.

## [1.1.0] - 2026-11-17

- `gpu-monitor` agora funciona com **GPUs NVIDIA**: uso por motor e VRAM (iguais aos da AMD), e temperatura, clocks, ventoinha (% e RPM), energia, PCIe, atividade do driver e estado de desempenho (P-state) via NVML, com NVAPI de reserva para GeForce antigas, onde o NVML não informa clocks nem uso. Testado numa GeForce GTX 550 Ti (Fermi, driver 391.35).
- O popup mostra o PCIe sem o "máx" quando o driver só informa a largura atual.
- Sem placa AMD nem NVIDIA, o aviso no ícone diz "Nenhuma GPU AMD ou NVIDIA encontrada".

## [1.0.0] - 2026-11-13

Primeira versão pública.

- `cpu-monitor`: uso por processador lógico, utilidade (a mesma do Gerenciador de Tarefas), frequência, memória. Com o PawnIO, em CPUs Intel: temperatura (DTS), energia (RAPL), frequência efetiva (APERF/MPERF) e tensão (VID).
- `gpu-monitor` (AMD): uso por motor (D3DKMT), VRAM dedicada e compartilhada, temperatura, clocks, ventoinha, energia e PCIe (ADL).
- Ícone de cilindro ou percentual, tooltip, popup ao vivo, menu com intervalo de 1 a 10 s e início automático.
- Pacote de instalação (`Instalar.cmd`) por usuário, sem administrador, com entrada em **Configurações → Aplicativos instalados** e desinstalador.

[1.3.0]: https://github.com/1155dosilicon/windows-extensions/releases/tag/v1.3.0
[1.2.1]: https://github.com/1155dosilicon/windows-extensions/releases/tag/v1.2.1
[1.2.0]: https://github.com/1155dosilicon/windows-extensions/releases/tag/v1.2.0
[1.1.0]: https://github.com/1155dosilicon/windows-extensions/releases/tag/v1.1.0
[1.0.0]: https://github.com/1155dosilicon/windows-extensions/releases/tag/v1.0.0
