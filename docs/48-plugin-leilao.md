# 48 — Plugin Leilão de Gado

Plugin (docs/47) para quem faz o GC de leilão de gado: cadastro dos leilões e lotes, e a operação com o lance.
Código em `app/plugins/gado/`; instalador: `.\scripts\plugin-installer.ps1 -Name gado`.

## Cadastro (botão Leilões...)

- Leilão: nome, local, telefones (um por linha).
- Lotes: número do lote, animais / quantidade, peso (kg). Adicionar / remover à mão ou **Importar Excel / CSV**:
  com cabeçalho acha as colunas pelo nome (lote; animais / quantidade / qtd / descrição; peso / kg), sem cabeçalho
  usa as colunas 1, 2, 3. Peso aceita `1.250`, `980,5`, `1250.5`. Leitura numa thread.
- Salvo em `%APPDATA%\obsMix\obsMix\plugins\obsmix-plugin-gado\gado.json` (gravado numa thread logo depois da
  mudança; ao fechar o obsMix, na hora). Não vai no projeto.

## Operação (aba Leilão, ao lado de List / Audio Mixer; solta em janela pelo pino)

- Escolhe o leilão e o lote (lista ou digitar o número + Enter; aí o cursor vai para o lance).
- Campos: LOTE, ANIMAIS, PESO, PESO @, R$ KG, R$ @, LANCE ATUAL.
  - **@ = peso / 30**; **R$ KG = lance / peso**; **R$ @ = lance / @**.
  - Ao contrário: digitar o **PESO @** muda o peso (× 30); digitar **R$ KG** ou **R$ @** muda o **lance**
    (R$ KG × peso, R$ @ × @). Lote, animais e peso editados aqui ficam salvos no lote.
- Lance: digita e Enter; botões +5 +10 +20 +50 +100 −10 −20 e Zerar. **Trocar de lote zera o lance**
  (como no Title Operator).
- Números no formato brasileiro (`12.000,00`).

## Saída para o GC

- **JSON** em `http://IP:8088/api/plugin/gado` (o endereço aparece embaixo do painel), uma lista com um objeto,
  como o Title Operator: `LEILAO`, `LOCAL`, `TELEFONE_1`..`TELEFONE_4` (um campo cada, sem juntar com `|`),
  `LOTE`, `ANIMAIS`, `PESO`, `PESO_ARROBA`, `LANCE`, `RS_KG`, `RS_ARROBA`, `PROXIMO` (lote seguinte).
- **Título do obsMix** (botão GC...): escolhe o título e o campo de cada valor (acha sozinho o campo com nome
  parecido: LOTE, PESO, LANCE...); manda por SetText só o que mudou.

## Testado (2026-12-17, Windows, no app)

Lote 22 (450 kg) → 15 @; lance 12.000 → R$ KG 26,67, R$ @ 800; +100 → 12.100; PESO @ 20 → 600 kg; R$ KG 30 →
lance 18.000; trocar para o lote 23 → lance 0,00; digitar 24 + Enter escolhe o lote; importar CSV com cabeçalho
(`Lote;Animais;Peso`, `1.250`, `980,5`). Não testado: Excel (.xlsx) real do usuário, envio ao título (GC...) num
título com esses campos, a janela solta, o instalador.

## Falta

- A parte de "rec" (o usuário vai explicar).
