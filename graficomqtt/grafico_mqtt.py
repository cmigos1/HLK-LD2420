import paho.mqtt.client as mqtt
import matplotlib.pyplot as plt
import matplotlib.animation as animation
from collections import deque
from datetime import datetime
import gc  

# Configurações MQTT
MQTT_BROKER = "10.240.11.104"  # IP do broker Mosquitto
MQTT_PORT = 1883
MQTT_TOPIC_DISTANCIA = "casa/sensor/distancia_cm"
MQTT_TOPIC_PRESENCA = "casa/sensor/presenca_estado"  

# Dados para o gráfico (últimos 100 pontos)
MAX_PONTOS = 100
distancias = deque([0] * MAX_PONTOS, maxlen=MAX_PONTOS)
ultimo_estado = "aguardando..."
ultimo_estado_anterior = ""  # Para detectar mudança de estado

# Callback quando conecta ao broker
def on_connect(client, userdata, flags, rc):
    if rc == 0:
        print(f"✓ Conectado ao broker MQTT: {MQTT_BROKER}:{MQTT_PORT}")
        client.subscribe(MQTT_TOPIC_DISTANCIA)
        client.subscribe(MQTT_TOPIC_PRESENCA)
        print(f"✓ Inscrito nos tópicos:")
        print(f"  - {MQTT_TOPIC_DISTANCIA}")
        print(f"  - {MQTT_TOPIC_PRESENCA}")
    else:
        print(f"✗ Falha ao conectar, código: {rc}")

# Callback quando recebe mensagem
def on_message(client, userdata, msg):
    global ultimo_estado
    
    payload = msg.payload.decode('utf-8')
    
    if msg.topic == MQTT_TOPIC_DISTANCIA:
        try:
            distancia = int(payload)
            distancias.append(distancia)
            print(f"Distância: {distancia} cm")
        except ValueError:
            print(f"Valor inválido recebido: {payload}")
    
    elif msg.topic == MQTT_TOPIC_PRESENCA:
        ultimo_estado = payload
        print(f"Estado (pino): {payload}")

# Inicializa o gráfico uma vez (fora da função de atualização)
fig, ax = plt.subplots(figsize=(10, 6))
fig.canvas.manager.set_window_title('Sensor LD2420 - MQTT')

# Cria os elementos gráficos uma única vez
x_data = list(range(MAX_PONTOS))
linha, = ax.plot(x_data, list(distancias), 'b-', linewidth=2, label='Distância (cm)')
preenchimento = ax.fill_between(x_data, list(distancias), alpha=0.3)

# Configurações fixas do gráfico
ax.set_xlabel('Amostras')
ax.set_ylabel('Distância (cm)')
ax.set_ylim(0, 800)
ax.set_xlim(0, MAX_PONTOS)
ax.legend(loc='upper right')
ax.grid(True, alpha=0.3)
titulo = ax.set_title(f'Sensor HLK-LD2420 - Pino Estado: {ultimo_estado.upper()}')

# Contador para garbage collection
frame_counter = 0

# Função para atualizar o gráfico (otimizada)
def atualizar_grafico(frame):
    global preenchimento, ultimo_estado_anterior, frame_counter
    

    y_data = list(distancias)
    linha.set_ydata(y_data)

    preenchimento.remove()
    preenchimento = ax.fill_between(x_data, y_data, alpha=0.3, color='blue')
    
    # Atualiza o título
    titulo.set_text(f'Sensor HLK-LD2420 - Pino Estado: {ultimo_estado.upper()}')
    
    # Atualiza cor de fundo apenas se o estado mudou
    if ultimo_estado != ultimo_estado_anterior:
        ultimo_estado_anterior = ultimo_estado
        if ultimo_estado == "presente":
            ax.set_facecolor('#ffe6e6')  # Vermelho claro - pessoa detectada
        elif ultimo_estado == "ausente":
            ax.set_facecolor('#e6ffe6')  # Verde claro - ninguém detectado
        else:
            ax.set_facecolor('#f0f0f0')  # Cinza - aguardando dados
    
    # Executa garbage collection a cada 50 frames para liberar memória
    frame_counter += 1
    if frame_counter >= 50:
        frame_counter = 0
        gc.collect()
    
    return linha, preenchimento, titulo

# Configura o cliente MQTT
client = mqtt.Client()
client.on_connect = on_connect
client.on_message = on_message

print("=" * 50)
print("  Gráfico MQTT - Sensor HLK-LD2420")
print("  (usando pino de estado para presença)")
print("=" * 50)
print(f"Conectando ao broker {MQTT_BROKER}:{MQTT_PORT}...")

try:
    client.connect(MQTT_BROKER, MQTT_PORT, 60)
except Exception as e:
    print(f"✗ Erro ao conectar: {e}")
    print("Verifique se o Mosquitto está rodando e o IP está correto.")
    exit(1)

# Inicia o loop MQTT em segundo plano
client.loop_start()

# Animação do gráfico (atualiza a cada 200ms) - usando blit para melhor performance
ani = animation.FuncAnimation(fig, atualizar_grafico, interval=200, blit=True, cache_frame_data=False)

print("\nGráfico aberto! Feche a janela para encerrar.")
plt.tight_layout()
plt.show()

# Encerra conexão MQTT ao fechar
client.loop_stop()
client.disconnect()
print("\n✓ Desconectado do broker MQTT.")
