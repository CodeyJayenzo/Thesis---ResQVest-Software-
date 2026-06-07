"""
Batangas Coastal Emergency Hotline Library System
- Loads predefined hotlines from JSON
- Finds nearest hotline to GPS coordinates
- Sends SMS alerts to nearest responder
- Easy to enable/disable
"""

import json
import os
from math import radians, cos, sin, asin, sqrt
from datetime import datetime
import database

# ============================================
# CONFIGURATION - Set to False to disable
# ============================================
ENABLE_HOTLINE_LIBRARY = True
LIBRARY_JSON_PATH = os.path.join('static', 'data', 'batangas_hotlines.json')

class HotlineLibrary:
    def __init__(self):
        self.hotlines = []
        self.enabled = ENABLE_HOTLINE_LIBRARY
        if self.enabled:
            self.load_library()
    
    def load_library(self):
        """Load hotlines from JSON file"""
        try:
            with open(LIBRARY_JSON_PATH, 'r', encoding='utf-8') as f:
                data = json.load(f)
                self.hotlines = data.get('hotlines', [])
                print(f"[Hotline Library] Loaded {len(self.hotlines)} predefined hotlines")
        except FileNotFoundError:
            print(f"[Hotline Library] Warning: {LIBRARY_JSON_PATH} not found")
            self.hotlines = []
        except Exception as e:
            print(f"[Hotline Library] Error loading library: {e}")
            self.hotlines = []
    
    def haversine_distance(self, lat1, lon1, lat2, lon2):
        """
        Calculate the great circle distance in meters between two points 
        on the earth (specified in decimal degrees)
        """
        # Convert decimal degrees to radians
        lon1, lat1, lon2, lat2 = map(radians, [lon1, lat1, lon2, lat2])
        
        # Haversine formula
        dlon = lon2 - lon1
        dlat = lat2 - lat1
        a = sin(dlat/2)**2 + cos(lat1) * cos(lat2) * sin(dlon/2)**2
        c = 2 * asin(sqrt(a))
        
        # Radius of earth in meters
        r = 6371000
        return c * r
    
    def find_nearest_hotline(self, device_lat, device_lng):
        """
        Find the nearest emergency hotline to given GPS coordinates
        
        Returns:
            dict: Nearest hotline with distance, or None if none found
        """
        if not self.enabled or not self.hotlines:
            return None
        
        nearest = None
        min_distance = float('inf')
        
        for hotline in self.hotlines:
            if 'lat' not in hotline or 'lng' not in hotline:
                continue
            
            distance = self.haversine_distance(
                device_lat, device_lng,
                hotline['lat'], hotline['lng']
            )
            
            if distance < min_distance:
                min_distance = distance
                nearest = hotline.copy()
                nearest['distance_meters'] = distance
                nearest['distance_km'] = round(distance / 1000, 2)
        
        return nearest
    
    def is_within_coverage(self, device_lat, device_lng, max_distance_km=50):
        """
        Check if device is within coverage area of any hotline
        
        Args:
            device_lat: Device latitude
            device_lng: Device longitude
            max_distance_km: Maximum distance to consider (default 50km)
        
        Returns:
            list: All hotlines within coverage range, sorted by distance
        """
        if not self.enabled or not self.hotlines:
            return []
        
        covered_hotlines = []
        max_distance_meters = max_distance_km * 1000
        
        for hotline in self.hotlines:
            if 'lat' not in hotline or 'lng' not in hotline:
                continue
            
            distance = self.haversine_distance(
                device_lat, device_lng,
                hotline['lat'], hotline['lng']
            )
            
            coverage_radius = hotline.get('coverage_radius', 15000)  # Default 15km
            
            if distance <= max_distance_meters:
                entry = hotline.copy()
                entry['distance_meters'] = distance
                entry['distance_km'] = round(distance / 1000, 2)
                entry['within_coverage'] = distance <= coverage_radius
                covered_hotlines.append(entry)
        
        # Sort by distance
        covered_hotlines.sort(key=lambda x: x['distance_meters'])
        return covered_hotlines
    
    def format_sos_message(self, device_id, device_lat, device_lng, nearest_hotline):
        """
        Format SMS message for SOS alert
        
        Returns:
            str: Formatted message
        """
        if not nearest_hotline:
            return f"""
🚨 MARITIME SOS ALERT 🚨
Device: {device_id}
Location: {device_lat:.6f}, {device_lng:.6f}
Google Maps: https://maps.google.com/?q={device_lat},{device_lng}
Time: {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}
Status: NO NEARBY RESCUE STATION FOUND
            """.strip()
        
        return f"""
🚨 MARITIME SOS ALERT 🚨
Device: {device_id}
Location: {device_lat:.6f}, {device_lng:.6f}
Nearest Station: {nearest_hotline['city']} ({nearest_hotline['distance_km']} km away)
Station: {nearest_hotline['name']}
Google Maps: https://maps.google.com/?q={device_lat},{device_lng}
Time: {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}
        """.strip()
    
    def send_sos_alert(self, device_id, device_lat, device_lng):
        """
        Send SOS alert to nearest emergency hotline
        
        Args:
            device_id: ID of device in distress
            device_lat: Device latitude
            device_lng: Device longitude
        
        Returns:
            dict: Result with nearest hotline and message status
        """
        if not self.enabled:
            return {
                'success': False,
                'error': 'Hotline library disabled',
                'nearest': None
            }
        
        # Find nearest hotline
        nearest = self.find_nearest_hotline(device_lat, device_lng)
        
        if not nearest:
            print(f"[Hotline Library] No hotlines found for device {device_id}")
            return {
                'success': False,
                'error': 'No nearby hotlines',
                'nearest': None
            }
        
        # Format message
        message = self.format_sos_message(device_id, device_lat, device_lng, nearest)
        
        # Log to console
        print("\n" + "="*70)
        print("[HOTLINE LIBRARY] SOS ALERT TRIGGERED")
        print("="*70)
        print(f"Device: {device_id}")
        print(f"Location: {device_lat:.6f}, {device_lng:.6f}")
        print(f"Nearest: {nearest['city']} - {nearest['distance_km']} km")
        print(f"Hotline: {nearest['hotline']}")
        print(f"Message:\n{message}")
        print("="*70 + "\n")
        
        # TODO: Integrate with SMS API (Twilio, Semaphore, etc.)
        # For now, just log the message
        
        # Save to database for tracking
        try:
            database.get_collection('sos_alerts').insert_one({
                'device_id': device_id,
                'location': {
                    'lat': device_lat,
                    'lng': device_lng
                },
                'nearest_hotline': {
                    'city': nearest['city'],
                    'name': nearest['name'],
                    'hotline': nearest['hotline'],
                    'distance_km': nearest['distance_km']
                },
                'message': message,
                'timestamp': datetime.utcnow(),
                'resolved': False
            })
        except Exception as e:
            print(f"[Hotline Library] Failed to save SOS alert: {e}")
        
        return {
            'success': True,
            'nearest': nearest,
            'message': message,
            'recipients': [nearest['hotline']]
        }
    
    def get_all_library_hotlines(self):
        """Get all library hotlines for display on map"""
        return self.hotlines if self.enabled else []
    
    def seed_database(self):
        """
        Seed database with library hotlines (one-time operation)
        Only seeds if category='library' hotlines don't exist
        """
        if not self.enabled:
            return {'success': False, 'error': 'Library disabled'}
        
        try:
            hotlines_collection = database.get_collection('hotlines')
            
            # Check if library hotlines already exist
            existing_count = hotlines_collection.count_documents({'category': 'library'})
            if existing_count > 0:
                return {
                    'success': False,
                    'error': f'{existing_count} library hotlines already exist'
                }
            
            # Insert all library hotlines
            inserted = hotlines_collection.insert_many(self.hotlines)
            
            print(f"[Hotline Library] Seeded {len(inserted.inserted_ids)} hotlines to database")
            
            return {
                'success': True,
                'inserted': len(inserted.inserted_ids)
            }
        except Exception as e:
            print(f"[Hotline Library] Seed failed: {e}")
            return {'success': False, 'error': str(e)}


# Global instance
hotline_library = HotlineLibrary()


# Helper functions for easy access
def find_nearest_rescue(device_lat, device_lng):
    """Quick access to find nearest hotline"""
    return hotline_library.find_nearest_hotline(device_lat, device_lng)


def send_sos_to_nearest(device_id, device_lat, device_lng):
    """Quick access to send SOS alert"""
    return hotline_library.send_sos_alert(device_id, device_lat, device_lng)


def get_coverage_hotlines(device_lat, device_lng, max_km=50):
    """Quick access to get all hotlines within range"""
    return hotline_library.is_within_coverage(device_lat, device_lng, max_km)