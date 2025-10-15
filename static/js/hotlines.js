let HL_MAP, HL_MARKERS=[], HL_INFO, HL_ADD_PREVIEW;
async function fetchHotlines(){
    const r = await fetch('/api/hotlines');
    const j = await r.json();
    if(!j.success) throw new Error(j.error||'Load failed');
    return j.hotlines;
}
function markerIcon(color){
    return {
        path:"M12 2C8.13 2 5 5.13 5 9c0 5.25 7 13 7 13s7-7.75 7-13c0-3.87-3.13-7-7-7z M12 11.5c-1.38 0-2.5-1.12-2.5-2.5S10.62 6.5 12 6.5s2.5 1.12 2.5 2.5S13.38 11.5 12 11.5z",
        fill: color,
        fillOpacity:1,
        stroke:'#0d120f',
        strokeWeight:1,
        scale:1.3,
        anchor:new google.maps.Point(12,22)
    };
}
const CAT_COLOR = {
    coastguard:'#ffb347',
    red_cross:'#ff6666',
    disaster:'#66FF99',
    police:'#66c2ff',
    navy:'#c299ff',
    fire:'#ff944d',
    mdrrmo:'#ffd966'
};
function fitBoundsForMarkers(){
    if(!HL_MARKERS.length) return;
    const b = new google.maps.LatLngBounds();
    HL_MARKERS.forEach(m=>b.extend(m.getPosition()));
    HL_MAP.fitBounds(b);
}
let HL_ALL_HOTLINES = [];
let HL_VIEW_MODE = 'all'; // 'all' | 'custom'
function buildList(hotlines){
    HL_ALL_HOTLINES = hotlines.slice(); // store
    renderList();
}
function renderList(){
    const list = document.getElementById('hl-list');
    const qInput = document.getElementById('hl-search');
    const q = (qInput.value||'').toLowerCase();
    list.innerHTML='';
    const filtered = HL_ALL_HOTLINES.filter(h=>{
        if(HL_VIEW_MODE==='custom' && h.category!=='custom') return false;
        return !q || (h.name+h.category+h.location+h.hotline).toLowerCase().includes(q);
    });
    filtered.forEach(h=>{
        const div = document.createElement('div');
        div.className='hl-item';
        div.dataset.id = h._id;
        div.innerHTML = `
            <div class="name">${h.name}</div>
            <div class="hotline">${h.hotline}</div>
            <div class="loc">${h.location}</div>
            <div class="cat">${h.category}</div>
            ${h.category==='custom' ? `
            <div class="actions">
                <button class="edit" data-id="${h._id}">Edit</button>
                <button class="delete" data-id="${h._id}">Delete</button>
            </div>`:''}
        `;
        div.addEventListener('click', e=>{
            // Ignore clicks on action buttons (handled separately)
            if(e.target.closest('.actions')) return;
            const mk = HL_MARKERS.find(m=>m.__id===h._id);
            if(mk){
                HL_MAP.panTo(mk.getPosition());
                google.maps.event.trigger(mk,'click');
            }
        });
        list.appendChild(div);
    });
}
document.getElementById('hl-search')?.addEventListener('input', renderList);
function addMarkers(hotlines){
    HL_INFO = new google.maps.InfoWindow();
    HL_MARKERS.forEach(m=>m.setMap(null));
    HL_MARKERS=[];
    hotlines.forEach(h=>{
        if(typeof h.lat !== 'number' || typeof h.lng !== 'number') return;
        const mk = new google.maps.Marker({
            position:{lat:h.lat,lng:h.lng},
            map:HL_MAP,
            title:h.name,
            icon: markerIcon(CAT_COLOR[h.category]||'#66FF99')
        });
        mk.__id = h._id;
        mk.addListener('click', ()=>{
            HL_INFO.setContent(`
                <div style="min-width:200px">
                  <strong>${h.name}</strong><br>
                  <span>${h.location}</span><br>
                  <span style="color:#2ecc71;">${h.hotline}</span><br>
                  <small style="opacity:.7;text-transform:uppercase;">${h.category}</small>
                </div>`);
            HL_INFO.open(HL_MAP, mk);
        });
        HL_MARKERS.push(mk);
    });
    fitBoundsForMarkers();
}
function setupLocationAutocomplete(){
    const locInput = document.getElementById('hl-add-location');
    if(!locInput || !google.maps.places) return;
    const autocomplete = new google.maps.places.Autocomplete(locInput, {
        fields: ['name','formatted_address','geometry'],
        componentRestrictions: { country: 'ph' }
    });
    autocomplete.addListener('place_changed', ()=>{
        const place = autocomplete.getPlace();
        if(!place.geometry || !place.geometry.location) return;
        const lat = place.geometry.location.lat();
        const lng = place.geometry.location.lng();
        document.getElementById('hl-add-lat').value = lat;
        document.getElementById('hl-add-lng').value = lng;
        // Normalize name / location if user typed fuzzy
        if(place.name && !document.getElementById('hl-add-name').value.trim()){
            document.getElementById('hl-add-name').value = place.name;
        }
        if(place.formatted_address){
            locInput.value = place.formatted_address;
        }
        // Preview marker
        previewAddMarker(lat, lng, document.getElementById('hl-add-name').value || place.name || 'Hotline');
    });

    // Fallback: on blur, geocode free text if no lat captured
    locInput.addEventListener('blur', ()=>{
        const latEl = document.getElementById('hl-add-lat');
        if(latEl.value) return;
        const q = locInput.value.trim();
        if(!q) return;
        const geocoder = new google.maps.Geocoder();
        geocoder.geocode({ address: q, componentRestrictions:{ country:'PH' }}, (res,status)=>{
            if(status === 'OK' && res[0]){
                const g = res[0].geometry.location;
                latEl.value = g.lat();
                document.getElementById('hl-add-lng').value = g.lng();
                previewAddMarker(g.lat(), g.lng(), document.getElementById('hl-add-name').value || q);
            }
        });
    });
}
function previewAddMarker(lat,lng,label){
    if(!HL_MAP) return;
    if(HL_ADD_PREVIEW) HL_ADD_PREVIEW.setMap(null);
    HL_ADD_PREVIEW = new google.maps.Marker({
        position:{lat,lng},
        map:HL_MAP,
        icon:{
            path: google.maps.SymbolPath.CIRCLE,
            scale:7,
            fillColor:'#ffffff',
            fillOpacity:1,
            strokeColor:'#66FF99',
            strokeWeight:2
        },
        title: label
    });
    HL_MAP.panTo({lat,lng});
    HL_MAP.setZoom(Math.max(HL_MAP.getZoom(), 14));
}
function initHotlineMap(){
    const el = document.getElementById('hl-map');
    HL_MAP = new google.maps.Map(el, {
        center:{lat:12.8797,lng:121.7740},
        zoom:6,
        gestureHandling:'greedy',
        mapTypeId:'roadmap',
        streetViewControl:false,
        fullscreenControl:false
    });
    setupLocationAutocomplete();
    fetchHotlines()
        .then(h=>{
            addMarkers(h);
            buildList(h);
        })
        .catch(err=>{
            document.getElementById('hl-list').innerHTML =
                `<div class="hl-item">Error: ${err.message}</div>`;
        });
}
window.initHotlineMap = initHotlineMap;
async function createHotline(name, location, hotline){
    const lat = document.getElementById('hl-add-lat')?.value || null;
    const lng = document.getElementById('hl-add-lng')?.value || null;
    const payload = { name, location, hotline };
    if(lat && lng) { payload.lat = parseFloat(lat); payload.lng = parseFloat(lng); }
    const r = await fetch('/api/hotlines', {
        method:'POST',
        headers:{'Content-Type':'application/json'},
        body: JSON.stringify(payload)
    });
    return r.json();
}
async function reloadHotlines(){
    try{
        const h = await fetchHotlines();
        addMarkers(h);
        buildList(h);
    }catch(err){
        console.error('Reload failed', err);
    }
}
document.addEventListener('DOMContentLoaded', ()=>{
    const form = document.getElementById('hl-add-form');
    if(!form) return;
    const fName = document.getElementById('hl-add-name');
    const fLoc  = document.getElementById('hl-add-location');
    const fPhone= document.getElementById('hl-add-phone');
    const msg   = document.getElementById('hl-add-msg');

    form.addEventListener('submit', async e=>{
        e.preventDefault();
        msg.textContent = '';
        form.classList.remove('success');
        const name = fName.value.trim();
        const loc = fLoc.value.trim();
        const phone = fPhone.value.trim();
        if(!name || !loc || !phone){
            msg.textContent = 'All fields required';
            return;
        }
        msg.textContent = 'Saving...';
        try{
            const res = await createHotline(name, loc, phone);
            if(res.success){
                msg.textContent = 'Added';
                form.classList.add('success');
                fName.value = '';
                fLoc.value = '';
                fPhone.value = '';
                if(HL_ADD_PREVIEW){ HL_ADD_PREVIEW.setMap(null); HL_ADD_PREVIEW=null; }
                document.getElementById('hl-add-lat').value='';
                document.getElementById('hl-add-lng').value='';
                reloadHotlines();
                setTimeout(()=>{ msg.textContent=''; form.classList.remove('success'); }, 1500);
            }else{
                msg.textContent = res.error || 'Failed';
            }
        }catch{
            msg.textContent = 'Network error';
        }
    });
});


// ---- Mode Toggle ----
document.getElementById('hl-mode-toggle')?.addEventListener('click', e=>{
    const btn = e.target.closest('button[data-mode]');
    if(!btn) return;
    HL_VIEW_MODE = btn.dataset.mode;
    [...e.currentTarget.querySelectorAll('button')].forEach(b=>b.classList.remove('active'));
    btn.classList.add('active');
    renderList();
});

// ---- Add / Edit Form Handling ----
const form = document.getElementById('hl-add-form');
const fId = document.getElementById('hl-edit-id');
const fName = document.getElementById('hl-add-name');
const fLoc = document.getElementById('hl-add-location');
const fPhone = document.getElementById('hl-add-phone');
const fLat = document.getElementById('hl-add-lat');
const fLng = document.getElementById('hl-add-lng');
const fMsg = document.getElementById('hl-add-msg');
const btnSubmit = document.getElementById('hl-submit-btn');
const btnCancel = document.getElementById('hl-cancel-edit');
const formTitle = document.getElementById('hl-form-title');

function enterEdit(h){
    fId.value = h._id;
    fName.value = h.name;
    fLoc.value = h.location;
    fPhone.value = h.hotline;
    fLat.value = h.lat ?? '';
    fLng.value = h.lng ?? '';
    btnSubmit.textContent = 'Save';
    formTitle.textContent = 'Edit Hotline';
    btnCancel.classList.remove('hidden');
    fMsg.textContent = '';
    if(typeof h.lat === 'number' && typeof h.lng === 'number'){
        previewAddMarker(h.lat, h.lng, h.name);
    }
    window.scrollTo({top:0, behavior:'smooth'});
}

function exitEdit(){
    fId.value = '';
    form.reset();
    fLat.value=''; fLng.value='';
    btnSubmit.textContent='Add';
    formTitle.textContent='Add Hotline';
    btnCancel.classList.add('hidden');
    fMsg.textContent='';
    if(HL_ADD_PREVIEW){ HL_ADD_PREVIEW.setMap(null); HL_ADD_PREVIEW=null; }
}

btnCancel?.addEventListener('click', exitEdit);

async function createHotline(name, location, hotline){
    const lat = fLat.value || null;
    const lng = fLng.value || null;
    const payload = { name, location, hotline };
    if(lat && lng){ payload.lat=parseFloat(lat); payload.lng=parseFloat(lng); }
    const r = await fetch('/api/hotlines', {
        method:'POST',
        headers:{'Content-Type':'application/json'},
        body: JSON.stringify(payload)
    });
    return r.json();
}

async function updateHotline(id, payload){
    const r = await fetch(`/api/hotlines/${id}`,{
        method:'PATCH',
        headers:{'Content-Type':'application/json'},
        body: JSON.stringify(payload)
    });
    return r.json();
}

form?.addEventListener('submit', async e=>{
    e.preventDefault();
    fMsg.textContent='';
    const name = fName.value.trim();
    const location = fLoc.value.trim();
    const phone = fPhone.value.trim();
    if(!name || !location || !phone){
        fMsg.textContent='All fields required';
        return;
    }
    fMsg.textContent = fId.value ? 'Saving...' : 'Adding...';
    try{
        let res;
        if(fId.value){
            const payload = { name, location, hotline: phone };
            if(fLat.value && fLng.value){
                payload.lat = parseFloat(fLat.value);
                payload.lng = parseFloat(fLng.value);
            }
            res = await updateHotline(fId.value, payload);
        }else{
            res = await createHotline(name, location, phone);
        }
        if(res.success){
            fMsg.style.color='#66FF99';
            fMsg.textContent = fId.value ? 'Updated' : 'Added';
            setTimeout(()=>{ fMsg.textContent=''; fMsg.style.color=''; },1200);
            if(HL_ADD_PREVIEW){ HL_ADD_PREVIEW.setMap(null); HL_ADD_PREVIEW=null; }
            if(!fId.value) form.reset();
            else exitEdit();
            await reloadHotlines();
        }else{
            fMsg.textContent = res.error || 'Failed';
        }
    }catch{
        fMsg.textContent='Network error';
    }
});

// ---- List actions (edit/delete for custom) ----
document.getElementById('hl-list')?.addEventListener('click', async e=>{
    const btn = e.target.closest('button');
    if(!btn) return;
    const id = btn.getAttribute('data-id');
    const itemDiv = btn.closest('.hl-item');
    const hotline = HL_ALL_HOTLINES.find(h=>h._id===id);
    if(btn.classList.contains('edit')){
        if(hotline && hotline.category==='custom'){
            enterEdit(hotline);
        }
    }else if(btn.classList.contains('delete')){
        if(!confirm('Delete this custom hotline?')) return;
        try{
            const r = await fetch(`/api/hotlines/${id}`, { method:'DELETE' });
            const j = await r.json();
            if(j.success){
                await reloadHotlines();
                if(fId.value===id) exitEdit();
            }else{
                alert(j.error||'Delete failed');
            }
        }catch{
            alert('Network error');
        }
    }
});

// Toggle Add Form
const addBox = document.getElementById('hl-add-box');
const toggleAddBtn = document.getElementById('hl-toggle-add');

function collapseAddBox(forceCollapse=false){
    if(forceCollapse){
        addBox.classList.add('collapsed');
        toggleAddBtn.classList.remove('active');
        toggleAddBtn.textContent = '+ Add Custom';
        return;
    }
    const collapsed = addBox.classList.toggle('collapsed');
    if(collapsed){
        toggleAddBtn.classList.remove('active');
        toggleAddBtn.textContent = '+ Add Custom';
    }else{
        toggleAddBtn.classList.add('active');
        toggleAddBtn.textContent = 'Close';
    }
}

toggleAddBtn?.addEventListener('click', (e)=>{
    e.preventDefault();
    collapseAddBox();
});

// Ensure exiting edit also collapses (hook into existing exitEdit if defined)
const _exitEditRef = typeof exitEdit === 'function' ? exitEdit : null;
window.exitEdit = function(){
    if(_exitEditRef) _exitEditRef();
    collapseAddBox(true);
};

// When entering edit ensure form visible
const _enterEditRef = typeof enterEdit === 'function' ? enterEdit : null;
window.enterEdit = function(h){
    if(addBox.classList.contains('collapsed')) collapseAddBox();
    if(_enterEditRef) _enterEditRef(h);
};

// Optional: start collapsed (already set in HTML); if you want open on custom mode toggle:
document.getElementById('hl-mode-toggle')?.addEventListener('click', e=>{
    const btn = e.target.closest('button[data-mode="custom"]');
    if(btn && addBox.classList.contains('collapsed')){
        // Do not auto open; uncomment to auto open on custom view
        // collapseAddBox();
    }
});