/**
 * WebSocket Client for Device Telemetry
 */
class DeviceWebSocketClient {
    constructor(url) {
        this.url = url;
        this.ws = null;
        this.reconnectInterval = 5000;
        this.reconnectTimer = null;
        this.listeners = {
            onTelemetry: [],
            onSOS: [],
            onConnect: [],
            onDisconnect: []
        };
        
        this.connect();
        this.updateStatusUI('disconnected');
    }
    
    connect() {
        console.log('[WS] Connecting to:', this.url);
        
        try {
            this.ws = new WebSocket(this.url);
            
            this.ws.onopen = () => {
                console.log('[WS] ✓ Connected');
                this.updateStatusUI('connected');
                this.emit('onConnect');
                
                if (this.reconnectTimer) {
                    clearTimeout(this.reconnectTimer);
                    this.reconnectTimer = null;
                }
            };
            
            this.ws.onmessage = (event) => {
                try {
                    const data = JSON.parse(event.data);
                    console.log('[WS] Received:', data);
                    
                    if (data.type === 'telemetry') {
                        this.emit('onTelemetry', data);
                    } else if (data.type === 'sos') {
                        this.emit('onSOS', data);
                    }
                } catch (e) {
                    console.error('[WS] Parse error:', e);
                }
            };
            
            this.ws.onerror = (error) => {
                console.error('[WS] Error:', error);
            };
            
            this.ws.onclose = () => {
                console.log('[WS] Disconnected');
                this.updateStatusUI('disconnected');
                this.emit('onDisconnect');
                this.scheduleReconnect();
            };
            
        } catch (error) {
            console.error('[WS] Connection error:', error);
            this.scheduleReconnect();
        }
    }
    
    scheduleReconnect() {
        if (this.reconnectTimer) return;
        
        console.log(`[WS] Reconnecting in ${this.reconnectInterval/1000}s...`);
        this.reconnectTimer = setTimeout(() => {
            this.reconnectTimer = null;
            this.connect();
        }, this.reconnectInterval);
    }
    
    on(event, callback) {
        if (this.listeners[event]) {
            this.listeners[event].push(callback);
        }
    }
    
    emit(event, data) {
        if (this.listeners[event]) {
            this.listeners[event].forEach(cb => cb(data));
        }
    }
    
    updateStatusUI(status) {
        const statusEl = document.getElementById('ws-connection-status');
        if (!statusEl) return;
        
        statusEl.className = 'ws-status';
        
        if (status === 'connected') {
            statusEl.classList.add('ws-connected');
            statusEl.innerHTML = '<span class="ws-dot"></span> Connected';
        } else {
            statusEl.classList.add('ws-disconnected');
            statusEl.innerHTML = '<span class="ws-dot"></span> Disconnected';
        }
    }
    
    send(data) {
        if (this.ws && this.ws.readyState === WebSocket.OPEN) {
            this.ws.send(JSON.stringify(data));
        } else {
            console.warn('[WS] Cannot send - not connected');
        }
    }
    
    disconnect() {
        if (this.reconnectTimer) {
            clearTimeout(this.reconnectTimer);
            this.reconnectTimer = null;
        }
        if (this.ws) {
            this.ws.close();
            this.ws = null;
        }
    }
}