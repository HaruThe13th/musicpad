// Garde MusicPad en mémoire dans le navigateur : après une première visite
// du site GitHub Pages, l'appli marche même sans connexion.
// (Ne sert pas quand on ouvre index.html directement depuis le disque.)
const CACHE = 'musicpad-v4';
const FILES = ['./', './index.html', './style.css', './app.js', './sounds.js', './mixer.js'];

self.addEventListener('install', (e) => {
  e.waitUntil(caches.open(CACHE).then((c) => c.addAll(FILES)).then(() => self.skipWaiting()));
});
self.addEventListener('activate', (e) => {
  e.waitUntil(
    caches.keys()
      .then((keys) => Promise.all(keys.filter((k) => k !== CACHE).map((k) => caches.delete(k))))
      .then(() => self.clients.claim())
  );
});
// réseau d'abord (pour avoir la dernière version), sinon la copie gardée
self.addEventListener('fetch', (e) => {
  if (e.request.method !== 'GET') return;
  e.respondWith(
    fetch(e.request)
      .then((res) => {
        const copy = res.clone();
        caches.open(CACHE).then((c) => c.put(e.request, copy));
        return res;
      })
      .catch(() => caches.match(e.request, { ignoreSearch: true }))
  );
});
