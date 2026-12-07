package br.ortese.ativa;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;
import com.getcapacitor.JSObject;
import com.getcapacitor.Plugin;
import com.getcapacitor.PluginCall;
import com.getcapacitor.PluginMethod;
import com.getcapacitor.annotation.CapacitorPlugin;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;

/**
 * @brief Plugin Capacitor que salva arquivos de texto (CSV) no aparelho.
 *
 * O WebView do Android ignora o download por link (`<a download>`) usado no
 * navegador, então o app chama este plugin para exportar movimentos e leituras.
 *
 * - Android 10 ou mais novo: pasta pública `Download/Ortese`, sem pedir permissão.
 * - Android 8 e 9: pasta `Documents` do próprio app
 *   (`Android/data/br.ortese.ativa/files/Documents`).
 *
 * | Método JS | Parâmetros | Resposta |
 * |---|---|---|
 * | `save()` | `{name, text, mimeType?}` | `{location}`: onde o arquivo ficou |
 */
@CapacitorPlugin(name = "FileSaver")
public class FileSaverPlugin extends Plugin {

    /** Subpasta de Downloads onde os arquivos são gravados. */
    private static final String FOLDER = "Ortese";

    /**
     * @brief Grava `text` em UTF-8 num arquivo novo chamado `name`.
     * @param call Chamada vinda do JavaScript.
     */
    @PluginMethod
    public void save(PluginCall call) {
        String name = call.getString("name");
        String text = call.getString("text");
        String mimeType = call.getString("mimeType", "text/csv");
        if (name == null || name.isEmpty() || text == null) {
            call.reject("Informe name e text.");
            return;
        }
        // Evita que o nome saia da pasta escolhida.
        name = name.replaceAll("[\\\\/:*?\"<>|]", "_");
        byte[] bytes = text.getBytes(StandardCharsets.UTF_8);
        try {
            JSObject result = new JSObject();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                result.put("location", saveToDownloads(name, mimeType, bytes));
            } else {
                result.put("location", saveToAppDocuments(name, bytes));
            }
            call.resolve(result);
        } catch (IOException | RuntimeException e) {
            call.reject("Não foi possível salvar o arquivo: " + e.getMessage());
        }
    }

    /**
     * @brief Salva em `Download/Ortese` pelo MediaStore (Android 10+).
     * @return Caminho mostrado ao usuário.
     */
    private String saveToDownloads(String name, String mimeType, byte[] bytes) throws IOException {
        ContentResolver resolver = getContext().getContentResolver();
        ContentValues values = new ContentValues();
        values.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
        values.put(MediaStore.MediaColumns.MIME_TYPE, mimeType);
        values.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/" + FOLDER);
        values.put(MediaStore.MediaColumns.IS_PENDING, 1);
        Uri uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
        if (uri == null) throw new IOException("MediaStore recusou o arquivo");
        try (OutputStream out = resolver.openOutputStream(uri)) {
            if (out == null) throw new IOException("sem acesso ao arquivo");
            out.write(bytes);
        } catch (IOException e) {
            resolver.delete(uri, null, null);
            throw e;
        }
        values.clear();
        values.put(MediaStore.MediaColumns.IS_PENDING, 0);
        resolver.update(uri, values, null, null);
        return Environment.DIRECTORY_DOWNLOADS + "/" + FOLDER + "/" + name;
    }

    /**
     * @brief Salva na pasta de documentos do app (Android 8 e 9).
     * @return Caminho absoluto do arquivo.
     */
    private String saveToAppDocuments(String name, byte[] bytes) throws IOException {
        File folder = getContext().getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS);
        if (folder == null) folder = getContext().getFilesDir();
        if (!folder.exists() && !folder.mkdirs()) throw new IOException("pasta indisponível");
        File file = new File(folder, name);
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(bytes);
        }
        return file.getAbsolutePath();
    }
}
