/**
 * @file sw.js
 * @brief Service worker: permite abrir o app sem internet depois da primeira visita.
 *
 * Busca sempre a versão da rede primeiro, para pegar atualizações, e guarda
 * uma cópia; sem internet, entrega a cópia guardada. Só é registrado na
 * versão web: no app Android os arquivos já vêm dentro do APK.
 */

/** Nome do cache; trocar o número descarta as cópias antigas. */
const CACHE = "ortese-v2";
/** Arquivos guardados na instalação, para o app abrir offline. */
const FILES = [
  "./",
  "index.html",
  "css/style.css",
  "js/app.js",
  "js/protocol.js",
  "js/readings.js",
  "js/transport.js",
  "manifest.webmanifest",
  "icons/icon.svg",
];

self.addEventListener("install", (event) => {
  event.waitUntil(caches.open(CACHE).then((cache) => cache.addAll(FILES)));
  self.skipWaiting();
});

self.addEventListener("activate", (event) => {
  event.waitUntil(
    caches.keys().then((keys) => Promise.all(keys.filter((k) => k !== CACHE).map((k) => caches.delete(k)))),
  );
  self.clients.claim();
});

self.addEventListener("fetch", (event) => {
  if (event.request.method !== "GET") return;
  // A documentação do código (/docs/) não faz parte do app: não vai para o cache.
  if (new URL(event.request.url).pathname.includes("/docs/")) return;
  event.respondWith(
    fetch(event.request)
      .then((response) => {
        const copy = response.clone();
        caches.open(CACHE).then((cache) => cache.put(event.request, copy));
        return response;
      })
      .catch(() => caches.match(event.request)),
  );
});
