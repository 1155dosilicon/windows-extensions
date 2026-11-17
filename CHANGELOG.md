# Changelog

Formato baseado em [Keep a Changelog](https://keepachangelog.com/pt-BR/1.1.0/); versões seguem [SemVer](https://semver.org/lang/pt-BR/).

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

[1.1.0]: https://github.com/1155dosilicon/cpu-gpu-monitor-windows/releases/tag/v1.1.0
[1.0.0]: https://github.com/1155dosilicon/cpu-gpu-monitor-windows/releases/tag/v1.0.0
