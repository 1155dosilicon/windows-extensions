# Changelog

Formato baseado em [Keep a Changelog](https://keepachangelog.com/pt-BR/1.1.0/); versões seguem [SemVer](https://semver.org/lang/pt-BR/).

## [Não publicado]

- Três monitores novos, no mesmo estilo dos atuais:
  - `ram-monitor` (roxo): em uso, disponível, em espera, livre, modificada, confirmada, pools, paginação, e tipo, velocidade e slots dos módulos (SMBIOS).
  - `disk-monitor` (verde): tempo ativo, leitura, gravação e tempo de resposta por disco físico, e espaço livre por unidade. O cilindro é o disco mais ocupado.
  - `net-monitor` (laranja): recebendo, enviando e uso do link por adaptador físico, com velocidade do link e IPv4. O cilindro é o % do link no adaptador mais ocupado.
- O instalador e o desinstalador cuidam dos cinco programas, e a entrada em Aplicativos instalados passa a se chamar "Monitores de CPU, GPU, RAM, disco e rede".
- As barras do popup podem ter rótulo próprio (o disco mostra o número do disco).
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

[1.1.0]: https://github.com/1155dosilicon/windows-extensions/releases/tag/v1.1.0
[1.0.0]: https://github.com/1155dosilicon/windows-extensions/releases/tag/v1.0.0
