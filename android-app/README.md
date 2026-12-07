# App Android (APK)

Versão nativa do app da órtese, feita com [Capacitor](https://capacitorjs.com).
As telas **não são copiadas**: o APK empacota a pasta [`../app`](../app/README.md).
Qualquer mudança em `app/` vale para a versão web e para o APK; basta gerar o
APK de novo.

A diferença está na comunicação USB: em vez de Web Serial/WebUSB do navegador, o
APK usa o plugin nativo `UsbSerial`
(`android/app/src/main/java/br/ortese/ativa/UsbSerialPlugin.java`). Ele é
baseado na biblioteca [usb-serial-for-android](https://github.com/mik3y/usb-serial-for-android),
que suporta o USB nativo do ESP32-S3 (CDC-ACM) e os conversores CP210x/CH34x.

## Comportamento no celular

- Ao plugar a órtese no USB-C, o Android pergunta se quer abrir o **Órtese
  Ativa**. Ao marcar *Sempre* / *Usar por padrão*, ele passa a abrir e conectar
  sozinho, sem pedir permissão de novo.
- Com o app já aberto, a conexão é automática ao plugar o cabo.
- Requisitos: Android 8.0 ou superior com USB OTG (praticamente todos os
  celulares atuais).

## Gerar o APK

Requisitos: Node.js, Android SDK (`ANDROID_HOME`) e um **JDK completo, com
`javac`**, versão 21 ou superior. O JDK que vem com o Android Studio serve.

```sh
cd android-app
npm install                      # só na primeira vez
JAVA_HOME=/snap/android-studio/current/jbr npm run apk
```

O APK sai em `android/app/build/outputs/apk/debug/app-debug.apk`. Para instalar:
copie para o celular e abra o arquivo (permita *instalar apps desconhecidos*),
ou, com o celular em modo de depuração USB, use
`adb install -r android/app/build/outputs/apk/debug/app-debug.apk`.

Depois de alterar algo em `app/`, rode `npm run apk` de novo. O passo
`cap sync` copia as telas atualizadas para dentro do projeto Android.

Para abrir no Android Studio: `npm run open`.

## Limitações conhecidas

- O WebView do Android não faz downloads, então os CSV (movimento e leituras
  salvas) são gravados pelo plugin nativo `FileSaverPlugin`, em
  `Download/Ortese` (Android 10+) ou na pasta `Documents` do app (Android 8–9).
- O APK de *debug* serve para testes. Para distribuir (Play Store ou instalação
  definitiva), é preciso gerar um APK/AAB *release* assinado com uma chave
  própria.
