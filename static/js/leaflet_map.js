/**
 * Leaflet + OpenStreetMap Implementation
 * Drop-in replacement for Google Maps
 */

class LeafletMapManager {
    constructor(containerId) {
        this.map = null;
        this.containerId = containerId;
        this.markers = new Map();
        this.geofences = new Map();
        this.selectedGeofences = new Set();
        this.drawingMode = null;
        this.currentShape = null;
        this.centerMarker = null;
        this.DEFAULT_CENTER = [14.5995, 120.9842]; // Manila
        this.DEFAULT_ZOOM = 12;
    }

    // Initialize map
    async init() {
        // Create map centered on Manila
        this.map = L.map(this.containerId).setView(this.DEFAULT_CENTER, this.DEFAULT_ZOOM);

        // Add OpenStreetMap tiles
        L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
            attribution: '© OpenStreetMap contributors',
            maxZoom: 19
        }).addTo(this.map);

        // Add map controls
        this.map.zoomControl.setPosition('topright');

        console.log('[Leaflet] Map initialized');
    }

    // Add or update device marker
    addDeviceMarker(deviceId, lat, lng, data = {}) {
        const latLng = [lat, lng];
        
        // Remove existing marker if present
        if (this.markers.has(deviceId)) {
            this.map.removeLayer(this.markers.get(deviceId));
        }

        // Create custom icon based on device type
        const iconUrl = data.type === 'lifevest' 
            ? 'data:image/svg+xml;base64,PHN2ZyB3aWR0aD0iMzIiIGhlaWdodD0iMzIiIHhtbG5zPSJodHRwOi8vd3d3LnczLm9yZy8yMDAwL3N2ZyI+PGNpcmNsZSBjeD0iMTYiIGN5PSIxNiIgcj0iMTIiIGZpbGw9IiNGRjQ0MzQiLz48L3N2Zz4='
            : 'data:image/svg+xml;base64,PHN2ZyB3aWR0aD0iMzIiIGhlaWdodD0iMzIiIHhtbG5zPSJodHRwOi8vd3d3LnczLm9yZy8yMDAwL3N2ZyI+PGNpcmNsZSBjeD0iMTYiIGN5PSIxNiIgcj0iMTIiIGZpbGw9IiM0Mjg1RjQiLz48L3N2Zz4=';

        const icon = L.icon({
            iconUrl: iconUrl,
            iconSize: [32, 32],
            iconAnchor: [16, 16],
            popupAnchor: [0, -16]
        });

        // Create marker
        const marker = L.marker(latLng, { icon: icon }).addTo(this.map);

        // Create popup content
        const popupContent = this.createPopupContent(deviceId, data);
        marker.bindPopup(popupContent);

        // Store marker
        this.markers.set(deviceId, marker);

        return marker;
    }

    // Create popup content for device
    createPopupContent(deviceId, data) {
        const battery = data.battery || {};
        const gps = data.gps || {};
        const gsm = data.gsm || {};
        const sos = data.sos_status || 'Inactive';

        return `
            <div style="min-width: 200px;">
                <h3 style="margin: 0 0 10px 0; color: #1a5f3f;">
                    ${deviceId}
                </h3>
                <div style="font-size: 12px;">
                    <p style="margin: 5px 0;">
                        <strong>Type:</strong> ${data.type || 'Unknown'}
                    </p>
                    <p style="margin: 5px 0;">
                        <strong>Battery:</strong> ${battery.percent || 0}%
                    </p>
                    <p style="margin: 5px 0;">
                        <strong>GPS:</strong> ${gps.fix_status || 'No Fix'}
                    </p>
                    <p style="margin: 5px 0;">
                        <strong>GSM:</strong> ${gsm.signal_strength || 'N/A'}
                    </p>
                    <p style="margin: 5px 0; color: ${sos === 'Active' ? '#FF4434' : '#4CAF50'};">
                        <strong>SOS:</strong> ${sos}
                    </p>
                </div>
            </div>
        `;
    }

    // Remove device marker
    removeDeviceMarker(deviceId) {
        if (this.markers.has(deviceId)) {
            this.map.removeLayer(this.markers.get(deviceId));
            this.markers.delete(deviceId);
        }
    }

    // Center map on device
    centerOnDevice(deviceId) {
        if (this.markers.has(deviceId)) {
            const marker = this.markers.get(deviceId);
            this.map.setView(marker.getLatLng(), 15);
            marker.openPopup();
        }
    }

    // Draw circular geofence
    startCircleGeofence() {
        this.drawingMode = 'circle';
        this.map.getContainer().style.cursor = 'crosshair';
        
        // Clear any existing drawing
        if (this.centerMarker) {
            this.map.removeLayer(this.centerMarker);
        }
        if (this.currentShape) {
            this.map.removeLayer(this.currentShape);
        }

        let center = null;
        let circle = null;
        let radiusLine = null;

        const onMapClick = (e) => {
            if (!center) {
                // First click: set center
                center = e.latlng;
                this.centerMarker = L.circleMarker(center, {
                    color: '#1a5f3f',
                    fillColor: '#2d8f5f',
                    fillOpacity: 0.5,
                    radius: 8
                }).addTo(this.map);

                // Create initial circle
                circle = L.circle(center, {
                    radius: 100,
                    color: '#1a5f3f',
                    fillColor: '#2d8f5f',
                    fillOpacity: 0.2,
                    weight: 2
                }).addTo(this.map);

                this.currentShape = circle;

                // Add mousemove to show radius
                this.map.on('mousemove', onMouseMove);
            }
        };

        const onMouseMove = (e) => {
            if (center && circle) {
                const radius = center.distanceTo(e.latlng);
                circle.setRadius(radius);
            }
        };

        const onDblClick = async (e) => {
            if (center && circle) {
                L.DomEvent.stop(e);
                
                // Finalize geofence
                const radius = circle.getRadius();
                
                try {
                    const response = await fetch('/api/geofences', {
                        method: 'POST',
                        headers: { 'Content-Type': 'application/json' },
                        body: JSON.stringify({
                            type: 'circle',
                            center: { lat: center.lat, lng: center.lng },
                            radius: radius
                        })
                    });

                    const result = await response.json();
                    if (result.success) {
                        this.geofences.set(result.id, circle);
                        circle.on('click', () => this.toggleGeofenceSelection(result.id, circle));
                        console.log('[Leaflet] Circle geofence created:', result.id);
                    }
                } catch (error) {
                    console.error('[Leaflet] Failed to create geofence:', error);
                }

                // Cleanup
                this.cleanup();
            }
        };

        this.map.on('click', onMapClick);
        this.map.on('dblclick', onDblClick);

        this.cleanup = () => {
            this.map.off('click', onMapClick);
            this.map.off('mousemove', onMouseMove);
            this.map.off('dblclick', onDblClick);
            this.map.getContainer().style.cursor = '';
            this.drawingMode = null;
            if (this.centerMarker) {
                this.map.removeLayer(this.centerMarker);
                this.centerMarker = null;
            }
        };
    }

    // Draw rectangular geofence
    startRectangleGeofence() {
        this.drawingMode = 'rectangle';
        this.map.getContainer().style.cursor = 'crosshair';

        let startPoint = null;
        let rectangle = null;

        const onMapClick = (e) => {
            if (!startPoint) {
                startPoint = e.latlng;
                
                rectangle = L.rectangle([startPoint, startPoint], {
                    color: '#1a5f3f',
                    fillColor: '#2d8f5f',
                    fillOpacity: 0.2,
                    weight: 2
                }).addTo(this.map);

                this.currentShape = rectangle;
                this.map.on('mousemove', onMouseMove);
            }
        };

        const onMouseMove = (e) => {
            if (startPoint && rectangle) {
                rectangle.setBounds([startPoint, e.latlng]);
            }
        };

        const onDblClick = async (e) => {
            if (startPoint && rectangle) {
                L.DomEvent.stop(e);

                const bounds = rectangle.getBounds();

                try {
                    const response = await fetch('/api/geofences', {
                        method: 'POST',
                        headers: { 'Content-Type': 'application/json' },
                        body: JSON.stringify({
                            type: 'rectangle',
                            bounds: {
                                north: bounds.getNorth(),
                                south: bounds.getSouth(),
                                east: bounds.getEast(),
                                west: bounds.getWest()
                            }
                        })
                    });

                    const result = await response.json();
                    if (result.success) {
                        this.geofences.set(result.id, rectangle);
                        rectangle.on('click', () => this.toggleGeofenceSelection(result.id, rectangle));
                        console.log('[Leaflet] Rectangle geofence created:', result.id);
                    }
                } catch (error) {
                    console.error('[Leaflet] Failed to create geofence:', error);
                }

                this.cleanup();
            }
        };

        this.map.on('click', onMapClick);
        this.map.on('dblclick', onDblClick);

        this.cleanup = () => {
            this.map.off('click', onMapClick);
            this.map.off('mousemove', onMouseMove);
            this.map.off('dblclick', onDblClick);
            this.map.getContainer().style.cursor = '';
            this.drawingMode = null;
            this.currentShape = null;
        };
    }

    // Toggle geofence selection
    toggleGeofenceSelection(id, shape) {
        if (this.selectedGeofences.has(id)) {
            this.selectedGeofences.delete(id);
            shape.setStyle({ color: '#1a5f3f', fillColor: '#2d8f5f' });
        } else {
            this.selectedGeofences.add(id);
            shape.setStyle({ color: '#FF4434', fillColor: '#FF4434' });
        }
    }

    // Delete selected geofences
    async deleteSelectedGeofences() {
        if (this.selectedGeofences.size === 0) {
            alert('No geofences selected');
            return;
        }

        const ids = Array.from(this.selectedGeofences);

        try {
            const response = await fetch('/api/geofences', {
                method: 'DELETE',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ ids })
            });

            const result = await response.json();
            if (result.success) {
                ids.forEach(id => {
                    if (this.geofences.has(id)) {
                        this.map.removeLayer(this.geofences.get(id));
                        this.geofences.delete(id);
                    }
                });
                this.selectedGeofences.clear();
                console.log('[Leaflet] Deleted geofences:', ids);
            }
        } catch (error) {
            console.error('[Leaflet] Failed to delete geofences:', error);
        }
    }

    // Load existing geofences
    async loadGeofences() {
        try {
            const response = await fetch('/api/geofences');
            const result = await response.json();

            if (result.success) {
                result.geofences.forEach(fence => {
                    let shape;
                    if (fence.type === 'circle') {
                        shape = L.circle([fence.center.lat, fence.center.lng], {
                            radius: fence.radius,
                            color: '#1a5f3f',
                            fillColor: '#2d8f5f',
                            fillOpacity: 0.2,
                            weight: 2
                        }).addTo(this.map);
                    } else if (fence.type === 'rectangle') {
                        const bounds = [
                            [fence.bounds.south, fence.bounds.west],
                            [fence.bounds.north, fence.bounds.east]
                        ];
                        shape = L.rectangle(bounds, {
                            color: '#1a5f3f',
                            fillColor: '#2d8f5f',
                            fillOpacity: 0.2,
                            weight: 2
                        }).addTo(this.map);
                    }

                    if (shape) {
                        this.geofences.set(fence._id, shape);
                        shape.on('click', () => this.toggleGeofenceSelection(fence._id, shape));
                    }
                });
                console.log(`[Leaflet] Loaded ${result.geofences.length} geofences`);
            }
        } catch (error) {
            console.error('[Leaflet] Failed to load geofences:', error);
        }
    }

    // Enable geofence selection mode
    enableSelectionMode() {
        this.map.getContainer().style.cursor = 'pointer';
        console.log('[Leaflet] Selection mode enabled');
    }

    // Disable drawing mode
    cancelDrawing() {
        if (this.cleanup) {
            this.cleanup();
        }
    }
}

// Global instance
let leafletMapManager = null;

// Initialize on page load
window.addEventListener('DOMContentLoaded', () => {
    const mapContainer = document.getElementById('map');
    if (mapContainer) {
        leafletMapManager = new LeafletMapManager('map');
        leafletMapManager.init().then(() => {
            leafletMapManager.loadGeofences();
        });
    }
});