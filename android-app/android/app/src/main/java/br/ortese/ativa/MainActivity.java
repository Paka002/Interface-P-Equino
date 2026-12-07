package br.ortese.ativa;

import android.os.Bundle;
import androidx.activity.EdgeToEdge;
import com.getcapacitor.BridgeActivity;

/**
 * @brief Atividade principal do app Android: abre o app web (pasta `app/`) num WebView.
 *
 * É também a atividade que o Android abre quando a órtese é plugada
 * (filtro `USB_DEVICE_ATTACHED` no AndroidManifest.xml).
 */
public class MainActivity extends BridgeActivity {

    /**
     * @brief Registra o plugin UsbSerialPlugin antes de iniciar o Capacitor.
     * @param savedInstanceState Estado salvo da atividade, se houver.
     */
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        registerPlugin(UsbSerialPlugin.class);
        super.onCreate(savedInstanceState);
        EdgeToEdge.enable(this);
    }
}
