# Driver Linux para a mesa digitalizadora T605

Driver em espaço de usuário para a mesa digitalizadora SZ PING-IT T605
(USB `08f2:6811`). Ele cria o dispositivo **T605 Virtual Pen** para
transmitir a posição, a proximidade e a pressão da caneta, e o dispositivo
**T605 Virtual Shortcuts** para os seis botões da mesa e os dois botões
da caneta. O editor GTK permite configurar atalhos, eixos e pressão,
acompanhar a pressão em tempo real e escolher um monitor.

## 1. Instalar as dependências e compilar

Os comandos abaixo são para Linux Mint e outras distribuições baseadas
em Debian. A inicialização automática por USB usa systemd e udev. A
seleção de monitor requer uma sessão X11.

```sh
sudo apt install build-essential python3-gi python3-gi-cairo gir1.2-gtk-3.0 xinput x11-xserver-utils
```

Abra um terminal no diretório do repositório e compile o driver.

```sh
make
```

Se o `make` informar “Nothing to be done for 'all'” ou “Nada a ser feito
para 'all'”, o executável já está atualizado.

## 2. Instalar a inicialização automática por USB

No mesmo diretório, execute os comandos abaixo.

```sh
touch settings.conf
sudo bash install-autostart.sh "$PWD/settings.conf"
```

O instalador copia o driver e o utilitário da sessão gráfica para
`/usr/local`, instala as configurações do systemd e do udev e carrega o
módulo `uinput`. O serviço usa o arquivo de configuração no caminho
informado ao instalador. Se você mover o arquivo, execute o instalador
novamente com o novo caminho.

Se o driver estiver rodando manualmente, encerre-o com Ctrl+C. Em
seguida, desconecte e reconecte a mesa. O serviço inicia ao conectar
a mesa e para ao desconectá-la. Confira o estado do serviço com o
comando abaixo.

```sh
systemctl list-units 't605@*.service'
```

Após atualizar o código-fonte, execute o `make` e o instalador novamente.
Depois, reconecte a mesa para que o serviço use o novo executável.
Para que o mapeamento de monitor funcione com o editor fechado, encerre
a sessão gráfica e entre novamente após instalar o utilitário.

### Executar manualmente para testes

Se você ainda não instalou a inicialização automática ou se o serviço
estiver parado, pode executar o driver no terminal.

```sh
sudo modprobe uinput
sudo ./t605 run
```

Pressione Ctrl+C para encerrar. Execute apenas uma instância do driver
por mesa. Por padrão, o driver lê o arquivo `settings.conf` no diretório
atual. Para usar outro arquivo, execute
`sudo ./t605 run --config /path/to/settings.conf`.

## 3. Configurar o driver

No diretório do repositório, abra o editor como seu usuário normal da
sessão gráfica.

```sh
/usr/bin/python3 t605_gui.py
```

Se você informou outro arquivo de configuração ao instalador, passe
o mesmo caminho ao editor com
`/usr/bin/python3 t605_gui.py /path/to/settings.conf`.

- Em **Buttons**, atribua uma tecla e combine Ctrl, Shift, Alt e Super
  em qualquer botão da mesa ou da caneta. O código de tecla `0` desativa
  um botão da mesa ou restaura a ação padrão de um botão da caneta.
  Ao usar `0`, desmarque todos os modificadores.
- Em **Axes and pressure**, troque os eixos, inverta qualquer direção
  e ajuste a faixa de pressão. A configuração padrão para a mesa na
  horizontal troca X e Y e inverte o movimento horizontal. Aumente o
  limite mínimo para ignorar pressões leves ou reduza o limite máximo
  para atingir a pressão total com menos força.

Clique em **Save**. Se estiver usando a inicialização automática,
reconecte a mesa para recarregar a configuração. Se iniciou o driver
manualmente, encerre-o e execute-o novamente.

### Criar um atalho no menu de aplicativos

Crie um atalho para seu usuário com os comandos abaixo.

```sh
mkdir -p "${XDG_DATA_HOME:-$HOME/.local/share}/applications"
nano "${XDG_DATA_HOME:-$HOME/.local/share}/applications/t605-settings.desktop"
```

Cole o conteúdo abaixo. Na linha `Exec`, substitua os dois caminhos de
exemplo pelos caminhos completos de `t605_gui.py` e do arquivo de
configuração que você informou ao instalador. Mantenha as aspas para
que os caminhos com espaços funcionem.

```ini
[Desktop Entry]
Type=Application
Name=T605 Settings
Exec=/usr/bin/python3 "/home/your-user/Projects/T605/t605_gui.py" "/home/your-user/Projects/T605/settings.conf"
Icon=preferences-system
Terminal=false
Categories=Settings;HardwareSettings;
```

Salve e feche o arquivo. Depois, procure por **T605 Settings** no menu
de aplicativos. O editor é executado com seu usuário normal.

### Editar a configuração manualmente

O arquivo [settings.conf](settings.conf) incluído no repositório é
um exemplo editável. As linhas de configuração dos botões contêm o
nome do botão físico, o código de tecla do Linux e uma máscara de
modificadores. Os seis botões da mesa são `top-left`, `top-right`,
`middle-left`, `middle-right`, `bottom-left` e `bottom-right`. Os
botões da caneta são `pen-1` e `pen-2`.

Os códigos de tecla do Linux estão em
`/usr/include/linux/input-event-codes.h`. Para combinar modificadores,
some os valores correspondentes. Ctrl vale `1`, Shift vale `2`,
Alt vale `4` e Super vale `8`. Por exemplo, `pen-1 44 1` atribui
Ctrl+Z, e `pen-2 44 3` atribui Ctrl+Shift+Z. Use a máscara `0` para
um atalho sem modificadores.

As opções dos eixos aceitam `0` ou `1`. O driver troca os eixos antes
de aplicar as inversões de direção. Os limites de pressão devem estar
entre `0` e `2047`, com o mínimo abaixo do máximo. O driver converte
linearmente esse intervalo em toda a faixa de saída. A configuração
padrão de eixos e pressão é a seguinte.

```text
swap-axes    1
invert-x     1
invert-y     0
pressure-min 0
pressure-max 2047
```

## 4. Conferir a pressão e escolher um monitor

Com o driver em execução, abra **Live pressure** para ver os últimos
oito segundos da pressão enviada aos aplicativos de desenho, já com os
ajustes de pressão aplicados. Para testar, desenhe um traço começando
com pouca pressão e aumente a força. Se o gráfico informar um erro
de acesso, execute o instalador novamente para atualizar a regra de
acesso à caneta virtual e reconecte a mesa.

No X11, abra **Display**. O editor lista os monitores ativos pelo nome
do conector e pela posição e resolução na área de trabalho. Escolha
um monitor ou **All displays** para usar todos, e clique em
**Apply and save display**. A seleção é aplicada imediatamente a
**T605 Virtual Pen**, independentemente das configurações dos botões
e dos eixos. Se o monitor escolhido for desconectado, a caneta usa
todos os monitores disponíveis até que ele seja reconectado.

A escolha do monitor é salva por usuário em `~/.config/t605/monitor`
ou no diretório definido por `XDG_CONFIG_HOME`. O utilitário da sessão
gráfica restaura a escolha após o login e quando a mesa ou o monitor
é reconectado.

## Solução de problemas

- **O driver não inicia ao conectar a mesa.** Reconecte-a após a
  instalação. Verifique o serviço com
  `systemctl list-units 't605@*.service'` e consulte os registros com
  `sudo journalctl -b -u 't605@*.service'`.
- **A caneta se move no eixo errado.** Verifique as opções em
  **Axes and pressure**, salve e reconecte a mesa. A aba **Display**
  define qual tela recebe os movimentos da caneta. As opções dos
  eixos definem a direção desses movimentos.
- **A caneta virtual não aparece durante o teste manual.** Execute o
  driver em um terminal da sessão gráfica do computador ao qual a
  mesa está conectada. Confira se `/dev/uinput` e os dispositivos
  `/dev/hidraw*` da mesa estão disponíveis.
- **A caneta parou após o comando de área total de uma versão anterior.**
  Reconecte a mesa para restaurar o modo padrão. As versões atuais
  usam esse modo durante a operação normal.

### Capturar relatórios para diagnóstico

Execute os comandos em um terminal da sessão gráfica. Pressione Ctrl+C
para encerrar cada captura.

```sh
sudo ./t605 capture > t605-pen.log
sudo ./t605 capture-buttons > t605-buttons.log
sudo ./t605 capture-raw > t605-raw.log
```

O comando `capture` decodifica a posição e a pressão da caneta.
O comando `capture-buttons` registra relatórios de teclado, controles
multimídia e comandos específicos do fabricante. O comando
`capture-raw` registra todos os relatórios da interface HID escolhida.
Esses comandos detectam automaticamente a interface da caneta ou
aceitam um argumento explícito no formato `/dev/hidrawN`.

## Licença

Este projeto é licenciado sob a [Licença Pública Geral GNU, versão 3](LICENSE).
