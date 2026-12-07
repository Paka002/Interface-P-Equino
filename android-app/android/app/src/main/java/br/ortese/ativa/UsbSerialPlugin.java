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

/**
 * Porta serial USB (OTG) para o app web.
 *
 * Métodos: list(), open({deviceId?}), write({data}), close().
 * Eventos: "data" {data: texto}, "detached", "attached".
 */
@CapacitorPlugin(name = "UsbSerial")
public class UsbSerialPlugin extends Plugin implements SerialInputOutputManager.Listener {

    private static final String ACTION_USB_PERMISSION = "br.ortese.ativa.USB_PERMISSION";
    private static final int ESPRESSIF_VID = 0x303A;
    private static final int BAUD_RATE = 115200;
    private static final int WRITE_TIMEOUT_MS = 1000;

    private UsbManager usbManager;
    private UsbSerialPort port;
    private SerialInputOutputManager ioManager;
    private PluginCall pendingOpenCall;
    // Bytes de um caractere UTF-8 que chegou partido entre dois pacotes USB.
    private ByteBuffer pendingBytes = ByteBuffer.allocate(0);
    private final CharsetDecoder decoder = StandardCharsets.UTF_8.newDecoder()
        .onMalformedInput(CodingErrorAction.REPLACE)
        .onUnmappableCharacter(CodingErrorAction.REPLACE);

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

    @Override
    public void load() {
        usbManager = (UsbManager) getContext().getSystemService(Context.USB_SERVICE);
        IntentFilter filter = new IntentFilter();
        filter.addAction(ACTION_USB_PERMISSION);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        ContextCompat.registerReceiver(getContext(), usbReceiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED);
    }

    @Override
    protected void handleOnDestroy() {
        closePort();
        try {
            getContext().unregisterReceiver(usbReceiver);
        } catch (IllegalArgumentException ignored) {
        }
    }

    // Ao plugar o cabo, o Android abre o app com esta intent (ver device_filter.xml).
    @Override
    protected void handleOnNewIntent(Intent intent) {
        super.handleOnNewIntent(intent);
        if (UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(intent.getAction())) {
            notifyListeners("attached", new JSObject());
        }
    }

    /** Drivers conhecidos + USB nativo do ESP32-S3 tratado como CDC-ACM. */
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

    private UsbSerialDriver pickDriver(int deviceId) {
        List<UsbSerialDriver> drivers = findDrivers();
        for (UsbSerialDriver driver : drivers) {
            if (deviceId < 0 || driver.getDevice().getDeviceId() == deviceId) return driver;
        }
        return null;
    }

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
        ioManager.start();
        JSObject result = new JSObject();
        result.put("name", driver.getDevice().getProductName());
        call.resolve(result);
    }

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

    @PluginMethod
    public void close(PluginCall call) {
        closePort();
        call.resolve();
    }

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

    @Override
    public void onNewData(byte[] data) {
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

    @Override
    public void onRunError(Exception e) {
        closePort();
        JSObject event = new JSObject();
        event.put("reason", e.getMessage());
        notifyListeners("detached", event);
    }
}
