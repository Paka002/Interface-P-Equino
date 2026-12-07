package br.ortese.ativa;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbManager;
import android.os.Build;
import androidx.core.content.ContextCompat;
import com.getcapacitor.JSArray;
import com.getcapacitor.JSObject;
import com.getcapacitor.Plugin;
import com.getcapacitor.PluginCall;
import com.getcapacitor.PluginMethod;
import com.getcapacitor.annotation.CapacitorPlugin;
import com.hoho.android.usbserial.driver.CdcAcmSerialDriver;
import com.hoho.android.usbserial.driver.ProbeTable;
import com.hoho.android.usbserial.driver.UsbSerialDriver;
import com.hoho.android.usbserial.driver.UsbSerialPort;
import com.hoho.android.usbserial.driver.UsbSerialProber;
import com.hoho.android.usbserial.util.SerialInputOutputManager;
import java.nio.ByteBuffer;
import java.nio.CharBuffer;
import java.nio.charset.CharsetDecoder;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * @brief Plugin Capacitor que dá ao app web acesso à porta serial USB (OTG).
 *
 * Usa a biblioteca usb-serial-for-android. O USB nativo do ESP32-S3
 * (fabricante 0x303A) é tratado como CDC-ACM quando a biblioteca não o
 * reconhece sozinha. A porta abre a 115200 baud com DTR e RTS desligados,
 * para não reiniciar a placa.
 *
 * Do lado JavaScript, é usado por `NativeSerialTransport` (app/js/transport.js).
 *
 * | Método JS | Parâmetros | Resposta |
 * |---|---|---|
 * | `list()` | — | `{devices: [{deviceId, vendorId, productId, name, hasPermission}]}` |
 * | `open()` | `{deviceId?}` | `{name}` |
 * | `write()` | `{data}` | — |
 * | `close()` | — | — |
 *
 * | Evento | Dados | Quando |
 * |---|---|---|
 * | `data` | `{data}` | texto recebido da placa (UTF-8 já decodificado) |
 * | `detached` | `{reason?}` | cabo desconectado ou erro de leitura |
 * | `attached` | — | órtese plugada com o app aberto |
 */
@CapacitorPlugin(name = "UsbSerial")
public class UsbSerialPlugin extends Plugin implements SerialInputOutputManager.Listener {

    /** Ação da intent que traz a resposta do pedido de permissão de USB. */
    private static final String ACTION_USB_PERMISSION = "br.ortese.ativa.USB_PERMISSION";
    /** Código de fabricante USB da Espressif (USB nativo do ESP32-S3). */
    private static final int ESPRESSIF_VID = 0x303A;
    /** Velocidade da porta serial, igual à do firmware. */
    private static final int BAUD_RATE = 115200;
    /** Tempo máximo de uma escrita na porta, em ms. */
    private static final int WRITE_TIMEOUT_MS = 1000;
    /**
     * Buffer de leitura USB, em bytes. Maior que um pacote (64 bytes), para
     * receber vários pacotes por leitura e não deixar a placa esperando.
     */
    private static final int READ_BUFFER_SIZE = 16 * 1024;

    /** Serviço de USB do Android. */
    private UsbManager usbManager;
    /** Porta aberta, ou `null`. */
    private UsbSerialPort port;
    /** Thread que lê a porta e chama onNewData(). */
    private SerialInputOutputManager ioManager;
    /** Chamada de open() esperando a resposta do pedido de permissão. */
    private PluginCall pendingOpenCall;
    /** Bytes de um caractere UTF-8 que chegou partido entre dois pacotes USB. */
    private ByteBuffer pendingBytes = ByteBuffer.allocate(0);
    /**
     * Thread que decodifica e entrega os dados ao JavaScript. Assim a thread de
     * leitura USB só lê e copia: se ela atrasar, o USB nativo do ESP32-S3
     * descarta o que não couber no buffer dele e as linhas chegam cortadas.
     */
    private final ExecutorService eventExecutor = Executors.newSingleThreadExecutor();
    /** Decodificador UTF-8 que troca bytes inválidos em vez de falhar. */
    private final CharsetDecoder decoder = StandardCharsets.UTF_8.newDecoder()
        .onMalformedInput(CodingErrorAction.REPLACE)
        .onUnmappableCharacter(CodingErrorAction.REPLACE);

    /** Recebe a resposta do pedido de permissão e o aviso de cabo desconectado. */
    private final BroadcastReceiver usbReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            String action = intent.getAction();
            if (ACTION_USB_PERMISSION.equals(action)) {
                PluginCall call = pendingOpenCall;
                pendingOpenCall = null;
                if (call == null) return;
                if (intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)) {
                    openPort(call);
                } else {
                    call.reject("Permissão de USB negada.", "PERMISSION_DENIED");
                }
            } else if (UsbManager.ACTION_USB_DEVICE_DETACHED.equals(action)) {
                UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (port != null && device != null && device.equals(port.getDriver().getDevice())) {
                    closePort();
                    notifyListeners("detached", new JSObject());
                }
            }
        }
    };

    /** Obtém o serviço de USB e registra o receptor de permissão e de desconexão. */
    @Override
    public void load() {
        usbManager = (UsbManager) getContext().getSystemService(Context.USB_SERVICE);
        IntentFilter filter = new IntentFilter();
        filter.addAction(ACTION_USB_PERMISSION);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        ContextCompat.registerReceiver(getContext(), usbReceiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED);
    }

    /** Fecha a porta e cancela o receptor quando o app é encerrado. */
    @Override
    protected void handleOnDestroy() {
        closePort();
        eventExecutor.shutdownNow();
        try {
            getContext().unregisterReceiver(usbReceiver);
        } catch (IllegalArgumentException ignored) {
        }
    }

    /**
     * @brief Emite `attached` quando a órtese é plugada com o app aberto.
     *
     * Ao plugar o cabo, o Android entrega esta intent (veja `res/xml/device_filter.xml`).
     * @param intent Intent recebida pela atividade.
     */
    @Override
    protected void handleOnNewIntent(Intent intent) {
        super.handleOnNewIntent(intent);
        if (UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(intent.getAction())) {
            notifyListeners("attached", new JSObject());
        }
    }

    /**
     * @brief Procura placas USB serial plugadas.
     * @return Drivers conhecidos; se não houver, o USB nativo do ESP32-S3 tratado como CDC-ACM.
     */
    private List<UsbSerialDriver> findDrivers() {
        List<UsbSerialDriver> drivers = UsbSerialProber.getDefaultProber().findAllDrivers(usbManager);
        if (!drivers.isEmpty()) return drivers;
        ProbeTable table = new ProbeTable();
        for (UsbDevice device : usbManager.getDeviceList().values()) {
            if (device.getVendorId() == ESPRESSIF_VID) {
                table.addProduct(device.getVendorId(), device.getProductId(), CdcAcmSerialDriver.class);
            }
        }
        return new UsbSerialProber(table).findAllDrivers(usbManager);
    }

    /**
     * @brief Lista as placas USB serial plugadas.
     * @param call Chamada do JS; resolve com `{devices: [...]}`.
     */
    @PluginMethod
    public void list(PluginCall call) {
        JSArray devices = new JSArray();
        for (UsbSerialDriver driver : findDrivers()) {
            UsbDevice device = driver.getDevice();
            JSObject item = new JSObject();
            item.put("deviceId", device.getDeviceId());
            item.put("vendorId", device.getVendorId());
            item.put("productId", device.getProductId());
            item.put("name", device.getProductName());
            item.put("hasPermission", usbManager.hasPermission(device));
            devices.put(item);
        }
        JSObject result = new JSObject();
        result.put("devices", devices);
        call.resolve(result);
    }

    /**
     * @brief Abre a porta serial, pedindo permissão ao usuário se preciso.
     * @param call Chamada do JS, com `deviceId` opcional (padrão: a primeira placa).
     *        Rejeita com `NOT_FOUND`, `PERMISSION_DENIED` ou `OPEN_FAILED`.
     */
    @PluginMethod
    public void open(PluginCall call) {
        if (port != null) {
            call.resolve();
            return;
        }
        UsbSerialDriver driver = pickDriver(call.getInt("deviceId", -1));
        if (driver == null) {
            call.reject("Órtese não encontrada. Verifique o cabo USB-C.", "NOT_FOUND");
            return;
        }
        UsbDevice device = driver.getDevice();
        if (usbManager.hasPermission(device)) {
            openPort(call);
            return;
        }
        pendingOpenCall = call;
        int flags = Build.VERSION.SDK_INT >= Build.VERSION_CODES.S ? PendingIntent.FLAG_MUTABLE : 0;
        Intent intent = new Intent(ACTION_USB_PERMISSION).setPackage(getContext().getPackageName());
        PendingIntent permission = PendingIntent.getBroadcast(getContext(), 0, intent, flags);
        usbManager.requestPermission(device, permission);
    }

    /**
     * @brief Escolhe a placa a abrir.
     * @param deviceId Identificador do Android, ou -1 para a primeira placa.
     * @return Driver encontrado, ou `null`.
     */
    private UsbSerialDriver pickDriver(int deviceId) {
        List<UsbSerialDriver> drivers = findDrivers();
        for (UsbSerialDriver driver : drivers) {
            if (deviceId < 0 || driver.getDevice().getDeviceId() == deviceId) return driver;
        }
        return null;
    }

    /**
     * @brief Abre a porta (já com permissão), configura 115200 8N1 e começa a ler.
     * @param call Chamada de open() a responder.
     */
    private void openPort(PluginCall call) {
        UsbSerialDriver driver = pickDriver(call.getInt("deviceId", -1));
        if (driver == null) {
            call.reject("Órtese desconectada.", "NOT_FOUND");
            return;
        }
        UsbDeviceConnection connection = usbManager.openDevice(driver.getDevice());
        if (connection == null) {
            call.reject("Não foi possível abrir o dispositivo USB.", "OPEN_FAILED");
            return;
        }
        // Com o USB nativo do ESP32-S3, a primeira porta é a serial (CDC).
        UsbSerialPort serialPort = driver.getPorts().get(0);
        try {
            serialPort.open(connection);
            serialPort.setParameters(BAUD_RATE, 8, UsbSerialPort.STOPBITS_1, UsbSerialPort.PARITY_NONE);
            // DTR/RTS desligados, como na interface web e na Python: evita reset da placa.
            try {
                serialPort.setDTR(false);
                serialPort.setRTS(false);
            } catch (Exception ignored) {
            }
        } catch (Exception e) {
            try {
                serialPort.close();
            } catch (Exception ignored) {
            }
            call.reject("Falha ao abrir a porta serial: " + e.getMessage(), "OPEN_FAILED");
            return;
        }
        port = serialPort;
        decoder.reset();
        pendingBytes = ByteBuffer.allocate(0);
        ioManager = new SerialInputOutputManager(port, this);
        ioManager.setReadBufferSize(Math.max(READ_BUFFER_SIZE, port.getReadEndpoint().getMaxPacketSize()));
        ioManager.start();
        JSObject result = new JSObject();
        result.put("name", driver.getDevice().getProductName());
        call.resolve(result);
    }

    /**
     * @brief Envia texto à placa.
     * @param call Chamada do JS com `data` (texto, enviado em UTF-8).
     *        Rejeita com `NOT_OPEN` ou `WRITE_FAILED`.
     */
    @PluginMethod
    public void write(PluginCall call) {
        String data = call.getString("data", "");
        if (port == null) {
            call.reject("Porta não conectada.", "NOT_OPEN");
            return;
        }
        try {
            port.write(data.getBytes(StandardCharsets.UTF_8), WRITE_TIMEOUT_MS);
            call.resolve();
        } catch (Exception e) {
            call.reject("Erro de escrita: " + e.getMessage(), "WRITE_FAILED");
        }
    }

    /**
     * @brief Fecha a porta.
     * @param call Chamada do JS.
     */
    @PluginMethod
    public void close(PluginCall call) {
        closePort();
        call.resolve();
    }

    /** Para a leitura e fecha a porta, se estiver aberta. */
    private void closePort() {
        if (ioManager != null) {
            ioManager.setListener(null);
            ioManager.stop();
            ioManager = null;
        }
        if (port != null) {
            try {
                port.close();
            } catch (Exception ignored) {
            }
            port = null;
        }
    }

    /**
     * @brief Recebe bytes da placa (thread de leitura USB) e os repassa para decodificar.
     *
     * Não faz nada demorado aqui, para a leitura continuar sem pausas.
     * @param data Bytes recebidos da placa.
     */
    @Override
    public void onNewData(byte[] data) {
        eventExecutor.execute(() -> deliver(data));
    }

    /**
     * @brief Decodifica os bytes recebidos e emite `data` com o texto.
     *
     * Roda na thread eventExecutor, na ordem de chegada. Um caractere UTF-8
     * partido entre dois pacotes fica guardado até chegar o resto.
     * @param data Bytes recebidos da placa.
     */
    private void deliver(byte[] data) {
        CharBuffer chars;
        synchronized (decoder) {
            ByteBuffer input = ByteBuffer.allocate(pendingBytes.remaining() + data.length);
            input.put(pendingBytes).put(data).flip();
            CharBuffer out = CharBuffer.allocate(input.remaining() + 1);
            decoder.decode(input, out, false);
            pendingBytes = input.slice();
            out.flip();
            chars = out;
        }
        JSObject event = new JSObject();
        event.put("data", chars.toString());
        notifyListeners("data", event);
    }

    /**
     * @brief Fecha a porta e emite `detached` quando a leitura falha.
     * @param e Erro de leitura (geralmente o cabo foi desconectado).
     */
    @Override
    public void onRunError(Exception e) {
        closePort();
        JSObject event = new JSObject();
        event.put("reason", e.getMessage());
        // Depois dos dados que ainda estão na fila, para manter a ordem.
        eventExecutor.execute(() -> notifyListeners("detached", event));
    }
}
