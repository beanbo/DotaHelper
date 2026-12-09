// Minimal service worker so mobile Chrome/Safari supports Add-to-Home-Screen PWA cleanly
self.addEventListener("install", () => self.skipWaiting());
self.addEventListener("activate", (event) => event.waitUntil(self.clients.claim()));
self.addEventListener("fetch", () => {
  // Always use live network for LAN companion app
});
