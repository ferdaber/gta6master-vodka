# GTAVI Master para vodka

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | **Português (Brasil)** | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Um trainer para o modo single-player de GTA VI no Windows x64, que funciona com os runners [vodka](https://github.com/skuza-oss/vodka) (larp) e [VIctory](https://github.com/Marvisak/VIctory). Ele é feito para a build Scarlett `1.0.2.1`. É um fork do [oakboat/gta6master](https://github.com/oakboat/gta6master) adaptado para o vodka.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Se o trainer deixou seu jogo mais divertido, que tal me pagar um café? Isso ajuda a manter as atualizações chegando. Muito obrigado pelo apoio! ❤️</p>

<p align="center">
  <img src="images/menu-favorites.png" alt="Favoritos" width="49%">
  <img src="images/menu-vehicle.png" alt="Veículo" width="49%">
</p>

## Início rápido

1. Abra o `vodka.exe` e carregue o modo História.
2. Execute o `gta6master.exe`. Mantenha `gta6master.dll` e `gta6master-cli.exe` na mesma pasta.
3. O trainer se injeta sozinho no `vodka.exe`. Para escolher a janela você mesmo, desmarque **Opções > Injetar automaticamente no vodka.exe**, selecione a janela e clique em **Injetar DLL**.
4. No jogo, aperte **Insert** ou **Home** para abrir o menu. Aperte **Esc** ou clique no **X** para fechar.
5. Para remover o trainer sem fechar o jogo, clique em **Descarregar DLL** ou simplesmente feche o `gta6master.exe`. Ao fechar, o loader descarrega o trainer de todos os jogos em que ele foi injetado.

Injete no `vodka.exe`, não no `vodka-launcher.exe`. Enquanto o menu está aberto, o jogo não lê o teclado nem o mouse.

## Novidades deste fork

- **Pesquisa.** Digite na caixa **Pesquisar (Ctrl+F)** no topo do menu para achar qualquer opção em qualquer aba. As caixas de seleção podem ser ligadas direto nos resultados; os outros resultados abrem a aba e destacam o controle. Clique na caixa vazia para ver as pesquisas recentes.
- **Favoritos.** Clique na estrela ☆ ao lado de uma opção para adicioná-la aos favoritos. A aba **Favoritos** aparece quando você tem pelo menos um. Arraste um favorito pela alça, ou use as setas dele, para mudar a ordem.
- **Ativar favoritos ao iniciar.** Na aba Favoritos, marque **Ativar automaticamente as opções favoritas ao iniciar o trainer**. Quando o jogo estiver pronto, seus favoritos são ativados um de cada vez. Eles ligam na ordem da lista; desligue o botão ▶ de um favorito para deixá-lo desligado ao iniciar.
- **Injeção automática.** O loader se injeta no `vodka.exe` assim que o encontra. Ele espera o jogo estar rodando há uns 15 segundos. Se você descarregar o trainer manualmente, ele não é injetado de novo na mesma janela do jogo.
- **Pausa enquanto o menu está aberto.** Marque **Opções > Pausar o jogo (Esc) antes de mostrar o trainer** no loader. Ao abrir o trainer pela tecla de atalho, ele aperta Esc no jogo primeiro, e ao fechar o menu aperta Esc de novo para continuar. Use só quando o jogo não estiver pausado, senão o Esc tira a pausa.
- **Fora do caminho após injetar.** O loader se esconde na área de notificação (os ícones ao lado do relógio) assim que o trainer é injetado. Clique no ícone dele para reabri-lo, ou clique com o botão direito nele para fechar o loader. Desative isso em **Opções > Minimizar o loader após injetar**.
- **Início pela pasta de mods do vodka.** Ative **Opções > Manter uma cópia na pasta de mods do vodka** no loader e o trainer inicia junto com o jogo, sem o `gta6master.exe`. O loader encontra o vodka se ele estiver aberto; se não, pede a pasta. Ele atualiza a cópia sempre que inicia, então abra-o de vez em quando para receber versões novas. Um trainer desativado no vodka continua desativado. Desative a opção para remover a cópia.
- **Controle.** Segure **RT (R2)** e aperte **direcional para a esquerda** para abrir ou fechar o menu. O direcional percorre o menu, **A (×)** seleciona, **B (○)** volta ou fecha o menu, **LB / RB (L1 / R1)** trocam de aba e **Y (△)** adiciona ou remove dos favoritos o item destacado. Em um controle deslizante, o direcional esquerda / direita muda o valor. Desative o atalho em **Configurações**.
- **Atualizações automáticas.** Ao abrir, o loader procura uma versão nova no GitHub, mostra as novidades e pergunta antes de instalar. Ele confere o download, descarrega o trainer, troca os arquivos e reinicia. Desative com **Opções > Procurar atualizações ao iniciar**, ou verifique na hora com **Opções > Procurar atualizações agora**. Uma versão recusada não é oferecida de novo ao iniciar.
- **Mais idiomas.** Inglês, chinês simplificado, alemão, francês, espanhol, italiano, português do Brasil, holandês, japonês e árabe.
- **Descarregar ao fechar.** Fechar o `gta6master.exe` descarrega o trainer dos jogos em que ele foi injetado.
- **Ícone do trainer.** Os programas usam o ícone do GTA VI com um selo “T” vermelho.
- As teclas do menu não conflitam com os atalhos F5–F10 do vodka: **Insert**/**Home** abrem o menu e **End** teleporta para o waypoint. Você pode trocá-las em **Configurações**.
- Caixa **Modo deus** na aba **Jogador** e **Munição infinita (todas as armas)** na aba **Armas**.

## Recursos

| Aba | Destaques |
| --- | --- |
| Jogador | Modo deus, vida e colete, fôlego infinito, nível de procurado e nunca procurado, corrida rápida, invisibilidade, sem ragdoll, morte com um tiro, arma de teleporte |
| Veículo | Gerar entre 329 modelos por categoria, com favoritos e recentes, pintura (cor primária e secundária), reparo e reparo automático, boost, nitro, pneus à prova de balas, combustível infinito, portas, luzes, extras |
| Armas | Pegar e equipar armas, coleções de armas, recarga de munição e munição infinita |
| Cheats do jogo | Os cheats do próprio jogo, combináveis: sem dano de queda, munição incendiária, escopeta explosiva, filtros de tela, dinheiro, colete, paraquedas, hora e clima, veículos de cheat |
| Teletransporte | Teleporte para o waypoint e automático, locais salvos, coordenadas, desfazer teleporte |
| Mundo | Hora e clima, velocidade do jogo (0.1x-2x), densidade de trânsito e pedestres, apagão, ações na área próxima |
| Progresso | Níveis do personagem, perfil criminal e pontuação, relacionamento (ambos podem ser travados), dinheiro e depósitos no banco BuckMe |
| Scripts | Suas próprias abas e automações em Lua |
| Configurações | Idioma, teclas do menu e tecla do waypoint, velocímetro na tela e unidade, log |

O noclip não está incluído: no runner vodka ele travava o jogo ([#9](https://github.com/dliedke/gta6master-vodka/issues/9)). Use o noclip do mod [Kerosene](https://github.com/ACDevkit/Kerosene).

A interface está disponível em inglês, chinês simplificado, alemão, francês, espanhol, italiano, português do Brasil, holandês, japonês e árabe. Por padrão ela segue o idioma de exibição do Windows e, se não houver, usa inglês. Para escolher outro, use **Idioma** no loader. Sua escolha, seus favoritos e suas configurações ficam salvos na sua conta do Windows.

## Scripts Lua

Coloque arquivos `.lua` em `%LOCALAPPDATA%\gta6master\scripts` e clique em **Recarregar scripts** na aba **Scripts**. Os scripts podem adicionar abas, ligar e desligar opções do trainer, chamar Natives do jogo e ler a memória. Veja a [referência de Lua](lua-scripting.md) (em inglês) e os [exemplos](../examples/).

## Linha de comando

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Solução de problemas

- Os logs ficam em `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. A seção **Log** da aba **Configurações** mostra as mensagens mais recentes.
- Se as opções continuarem cinza, o jogo ainda está carregando. Espere um pouco. O trainer continua tentando por alguns minutos depois da injeção.
- Muitos recursos ainda não foram totalmente testados no jogo. Por favor, avise sobre qualquer coisa que não funcione direito.

## Compilação

Você precisa do Visual Studio com a carga de trabalho “Desenvolvimento para desktop com C++” e do CMake 3.24 ou mais recente.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Os programas são gerados em `build\bin\Release`. O GitHub Actions também gera um ZIP de Release a cada push no `main`.

## Créditos

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)**, de oakboat e colaboradores, é o trainer original. Quase tudo aqui vem desse projeto. Deixe uma estrela e apoie.
- **[vodka](https://github.com/skuza-oss/vodka)** e **[VIctory](https://github.com/Marvisak/VIctory)** são os runners com que o trainer funciona.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** e **[Lua](https://www.lua.org/)** são usados sob suas próprias licenças, que vêm no ZIP da release.

## Dica: o final feliz

GTA VI tem um final feliz, **Dois Anos Depois** (Two Years Later), em que Jason e Lucia sobrevivem e ficam juntos com o filho. Abaixo há spoilers do fim da história.

<details>
<summary>Como conseguir o final <b>Dois Anos Depois</b></summary>

**1. Requisitos antes da última missão**

| Requisito | Necessário | No trainer |
| --- | --- | --- |
| Relacionamento | 🔥 Pegando Fogo (4/4) | Aba **Progresso**: coloque **Pontos de relacionamento** em 100, clique em **Definir** e ligue **Travar o relacionamento** |
| Perfil criminal do Jason | Profissional | Aba **Progresso**, **Jason**: escolha **Profissional** em **Perfil do Jason** e ligue **Travar o perfil do Jason** |
| Perfil criminal da Lucia | Profissional | Aba **Progresso**, **Lucia**: escolha **Profissional** em **Perfil da Lucia** e ligue **Travar o perfil da Lucia** |
| Poupança familiar no BuckMe | US$ 2.000.000 | Aba **Progresso**, **Dinheiro e vantagens**: deposite o dinheiro e depois passe para a poupança familiar no jogo |

O dinheiro precisa estar depositado na poupança familiar. Dinheiro nas contas individuais não conta.

**2. Escolhas na missão final**

1. Atire no Méndez e recuse o acordo dele.
2. Na ponte, escolha **Fugir a nado** (Swim for It).
3. Quando aparecer a opção **Sair** (Exit), saia do carro com a Lucia antes que o tempo acabe.
4. Jason precisa sair desarmado.

**3. O que acontece no final feliz?**

Jason é preso, Lucia consegue escapar e, dois anos depois, usa o dinheiro para conseguir a liberdade dele. Os dois vão embora juntos com o filho.

Se você já zerou, não precisa necessariamente começar de novo. Depois dos créditos, você ainda pode melhorar o perfil criminal e juntar dinheiro. Porém, o nível do relacionamento fica travado, então pode ser preciso um save anterior.

</details>
