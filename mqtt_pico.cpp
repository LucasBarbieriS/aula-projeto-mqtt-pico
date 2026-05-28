#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "hardware/adc.h"

#include "lwip/apps/mqtt.h"
#include "bsp/board.h"

/*
 * Credenciais da rede Wi-Fi
 */
#define WIFI_SSID "REDE"
#define WIFI_PASS "SENHA"

/*
 * Endereço IP do broker MQTT
 */
#define MQTT_SERVER "34.243.217.54"

/*
 * Tópicos MQTT utilizados no projeto
 */
#define TOPICO_TEMP "/seu_nome/seu_ra/temperatura"
#define TOPICO_LED  "/seu_nome/seu_ra/led"

/*
 * Ponteiro global do cliente MQTT
 */
mqtt_client_t *cliente_mqtt;

/*
 * Variável utilizada para indicar se a conexão MQTT
 * foi realizada com sucesso
 */
volatile bool mqtt_conectado = false;

/*
 * Variável que armazena o intervalo de pisca do LED
 * em segundos.
 * 
 * Caso o valor seja 0 o LED permanece desligado.
 */
volatile int intervalo_led = 0;

/*
 * Variáveis auxiliares para controle do temporizador
 * do LED
 */
absolute_time_t ultimo_toggle;
bool estado_led = false;

/*
 * Estrutura contendo as informações do cliente MQTT
 */
struct mqtt_connect_client_info_t info_cliente = {
    "pico_w_client", /* ID do cliente MQTT */
    NULL,            /* Usuário */
    NULL,            /* Senha */
    60,              /* Keep Alive */
    NULL,            /* Tópico Last Will */
    NULL,            /* Mensagem Last Will */
    0,               /* QoS Last Will */
    0                /* Last Will Retain */
};

/*
 * Função responsável por realizar a leitura da
 * temperatura interna do RP2040
 * 
 * O sensor interno está conectado no canal ADC 4
 */
float ler_temperatura()
{
    /*
     * Seleciona o ADC do sensor interno
     */
    adc_select_input(4);

    /*
     * Realiza a leitura bruta do ADC
     */
    uint16_t raw = adc_read();

    /*
     * Conversão do valor ADC para tensão
     */
    const float conversao = 3.3f / (1 << 12);

    float tensao = raw * conversao;

    /*
     * Fórmula oficial da Raspberry Pi para
     * cálculo da temperatura
     */
    float temperatura =
        27.0f - (tensao - 0.706f) / 0.001721f;

    return temperatura;
}

/*
 * Callback (Evento/Interrupção) mqtt_requisicao_cb
 * 
 * Sinaliza o status das operações MQTT
 * como publish e subscribe.
 * 
 * ----- Parâmetros -----
 * 
 * void *arg -> dados genéricos definidos pelo usuário
 * 
 * err_t err -> status da requisição MQTT
 */
static void mqtt_requisicao_cb(void *arg, err_t err)
{
    printf("Status requisicao MQTT: %d\n", err);
}

/*
 * Callback mqtt_dados_recebidos_cb
 * 
 * Responsável por receber os dados enviados
 * através de um tópico MQTT.
 * 
 * Neste projeto os dados recebidos serão utilizados
 * para controlar o intervalo de pisca do LED.
 * 
 * ----- Parâmetros -----
 * 
 * void *arg -> dados genéricos do usuário
 * 
 * const uint8_t *dados -> buffer contendo os dados recebidos
 * 
 * uint16_t tamanho -> tamanho da mensagem recebida
 * 
 * uint8_t flags -> flags de controle MQTT
 */
static void mqtt_dados_recebidos_cb(
    void *arg,
    const uint8_t *dados,
    uint16_t tamanho,
    uint8_t flags)
{
    /*
     * Buffer auxiliar para armazenar a mensagem
     * recebida.
     * 
     * O MQTT não garante que a string recebida
     * termine com '\0', então é necessário copiar
     * manualmente.
     */
    char buffer[64];

    memset(buffer, 0, sizeof(buffer));

    memcpy(buffer, dados, tamanho);

    printf("Mensagem recebida: %s\n", buffer);

    /*
     * Converte a mensagem recebida para inteiro
     */
    char *endptr;

    long valor = strtol(buffer, &endptr, 10);

    /*
     * Verifica se a mensagem recebida é um
     * número inteiro positivo
     */
    if (*endptr == '\0' && valor > 0)
    {
        intervalo_led = valor;

        printf("Novo intervalo LED: %d segundos\n",
               intervalo_led);
    }
    else
    {
        /*
         * Caso o valor recebido seja inválido
         * ou igual a 0:
         * 
         * - para o temporizador
         * - desliga o LED
         */
        intervalo_led = 0;

        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);

        printf("LED desligado\n");
    }
}

/*
 * Callback mqtt_recebendo_publicacao_cb
 * 
 * Sinaliza em qual tópico MQTT os dados
 * estão sendo recebidos.
 * 
 * ----- Parâmetros -----
 * 
 * void *arg -> dados genéricos do usuário
 * 
 * const char *topico -> nome do tópico MQTT
 * 
 * uint32_t tamanho -> tamanho do tópico
 */
static void mqtt_recebendo_publicacao_cb(
    void *arg,
    const char *topico,
    uint32_t tamanho)
{
    printf("Mensagem no topico: %s\n", topico);
}

/*
 * Callback mqtt_conectado_cb
 * 
 * Executado quando o broker MQTT aceita
 * a conexão do cliente.
 * 
 * ----- Parâmetros -----
 * 
 * mqtt_client_t *client -> cliente MQTT
 * 
 * void *arg -> dados genéricos do usuário
 * 
 * mqtt_connection_status_t status -> status da conexão
 */
static void mqtt_conectado_cb(
    mqtt_client_t *client,
    void *arg,
    mqtt_connection_status_t status)
{
    /*
     * Verifica se a conexão foi aceita
     */
    if (status == MQTT_CONNECT_ACCEPTED)
    {
        printf("MQTT conectado!\n");

        mqtt_conectado = true;

        /*
         * Realiza inscrição (subscribe)
         * no tópico de controle do LED
         */
        mqtt_sub_unsub(
            client,
            TOPICO_LED,
            0,
            mqtt_requisicao_cb,
            NULL,
            1);

        printf("Inscrito no topico LED\n");
    }
    else
    {
        printf("Falha MQTT: %d\n", status);
    }
}

/*
 * Função responsável por publicar
 * a temperatura da CPU no tópico MQTT
 */
void publicar_temperatura()
{
    /*
     * Realiza leitura da temperatura
     */
    float temperatura = ler_temperatura();

    /*
     * Buffer para converter o valor float
     * em string
     */
    char mensagem[64];

    sprintf(mensagem, "%.2f", temperatura);

    printf("Publicando temperatura: %s\n",
           mensagem);

    /*
     * Publica a mensagem MQTT
     */
    mqtt_publish(
        cliente_mqtt,
        TOPICO_TEMP,
        mensagem,
        strlen(mensagem),
        0,
        0,
        mqtt_requisicao_cb,
        NULL);
}

int main()
{
    /*
     * Inicializa comunicação serial USB
     */
    stdio_init_all();

    sleep_ms(5000);

    /*
     * Inicializa o chip Wi-Fi CYW43
     */
    if (cyw43_arch_init())
    {
        printf("Erro WiFi\n");
        return -1;
    }

    /*
     * Configura o Wi-Fi em modo Station
     */
    cyw43_arch_enable_sta_mode();

    printf("Conectando WiFi...\n");

    /*
     * Realiza conexão na rede Wi-Fi
     */
    if (cyw43_arch_wifi_connect_timeout_ms(
            WIFI_SSID,
            WIFI_PASS,
            CYW43_AUTH_WPA2_AES_PSK,
            30000))
    {
        printf("Falha WiFi\n");
        return -1;
    }

    printf("WiFi conectado\n");

    /*
     * Inicializa o ADC
     */
    adc_init();

    /*
     * Habilita sensor interno de temperatura
     */
    adc_set_temp_sensor_enabled(true);

    /*
     * Converte o endereço IP do broker MQTT
     */
    ip_addr_t endereco_mqtt;

    ip4addr_aton(MQTT_SERVER, &endereco_mqtt);

    /*
     * Cria cliente MQTT
     */
    cliente_mqtt = mqtt_client_new();

    /*
     * Registra callbacks de recebimento MQTT
     */
    mqtt_set_inpub_callback(
        cliente_mqtt,
        mqtt_recebendo_publicacao_cb,
        mqtt_dados_recebidos_cb,
        NULL);

    /*
     * Solicita conexão MQTT ao broker
     */
    err_t erro = mqtt_client_connect(
        cliente_mqtt,
        &endereco_mqtt,
        1883,
        mqtt_conectado_cb,
        NULL,
        &info_cliente);

    /*
     * Verifica erro de conexão MQTT
     */
    if (erro != ERR_OK)
    {
        printf("Erro conexao MQTT\n");
        return -1;
    }

    /*
     * Variável utilizada para detectar
     * borda de subida do botão
     */
    bool ultimo_botao = false;

    while (true)
    {
        /*
         * Mantém a pilha de rede funcionando
         */
        cyw43_arch_poll();

        /*
         * Leitura do botão BOOTSEL
         */
        bool botao = board_button_read();

        /*
         * Detecta pressionamento do botão
         */
        if (botao && !ultimo_botao)
        {
            /*
             * Publica temperatura somente
             * se MQTT estiver conectado
             */
            if (mqtt_conectado)
            {
                publicar_temperatura();
            }
        }

        /*
         * Atualiza estado anterior do botão
         */
        ultimo_botao = botao;

        /*
         * Controle do temporizador do LED
         */
        if (intervalo_led > 0)
        {
            /*
             * Verifica se o tempo configurado
             * foi atingido
             */
            if (absolute_time_diff_us(
                    ultimo_toggle,
                    get_absolute_time()) >=
                intervalo_led * 1000000)
            {
                /*
                 * Atualiza instante da troca
                 */
                ultimo_toggle = get_absolute_time();

                /*
                 * Inverte estado do LED
                 */
                estado_led = !estado_led;

                /*
                 * Atualiza LED físico
                 */
                cyw43_arch_gpio_put(
                    CYW43_WL_GPIO_LED_PIN,
                    estado_led);
            }
        }

        sleep_ms(50);
    }
}