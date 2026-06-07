function toast(msg, ok=true){
    const el = document.getElementById('toast');
    el.textContent = msg;
    el.style.borderColor = ok ? '#3d8f47' : '#a33c3c';
    el.style.background = ok ? '#1e1e1e' : '#2a1818';
    el.classList.add('show');
    setTimeout(()=>el.classList.remove('show'), 3000);
}

(async function managementPage(){
    const form = document.getElementById('workerForm');
    const list = document.getElementById('workersList');

    async function loadWorkers(){
        if(!list) return;
        list.innerHTML = '<div class="acct" style="justify-content:center;opacity:.6;">Loading...</div>';
        try{
            const r = await fetch('/api/workers');
            const j = await r.json();
            if(!j.success){
                list.innerHTML = `<div class="acct" style="justify-content:center;opacity:.6;">${j.error||'Load failed'}</div>`;
                return;
            }
            if(!j.workers.length){
                list.innerHTML = '<div class="acct" style="justify-content:center;opacity:.6;">No accounts</div>';
                return;
            }
            list.innerHTML = '';
            j.workers.forEach(w=>{
                const d = document.createElement('div');
                d.className='acct';
                d.innerHTML = `
                  <div class="meta">
                    <strong>${w.name||''}</strong><br>
                    <span>${w.email||''}</span><br>
                    <span>${w.identifier||''}</span><br>
                    <span class="role">${w.role}</span>
                  </div>
                  <div class="actions">
                    <button class="edit" data-id="${w._id}">Edit</button>
                    <button class="delete" data-id="${w._id}">Del</button>
                  </div>`;
                list.appendChild(d);
            });
        }catch{
            list.innerHTML = '<div class="acct" style="justify-content:center;opacity:.6;">Network error</div>';
        }
    }

    form?.addEventListener('submit', async e=>{
        e.preventDefault();
        const name = document.getElementById('w-name').value.trim();
        const email = document.getElementById('w-email').value.trim();
        const phone = document.getElementById('w-phone').value.trim();
        const password = document.getElementById('w-password').value;
        const role = document.getElementById('w-role').value;
        const identifier = document.getElementById('w-identifier').value.trim();
        if(!name || !email || !password || !identifier){
            alert('Fill required fields');
            return;
        }
        try{
            const r = await fetch('/api/workers', {
                method:'POST',
                headers:{'Content-Type':'application/json'},
                body: JSON.stringify({ name, email, phone, password, role, identifier })
            });
            const j = await r.json();
            if(j.success){
                toast('Account created');
                form.reset();
                loadWorkers();
            } else {
                toast(j.error || 'Create failed', false);
            }
        }catch{
            toast('Network error', false);
        }
    });

    const editModal = document.getElementById('editWorkerModal');
    const editForm = document.getElementById('editWorkerForm');
    const ewMsg = document.getElementById('ew-msg');
    const fId = document.getElementById('ew-id');
    const fName = document.getElementById('ew-name');
    const fPhone = document.getElementById('ew-phone');
    const fRole = document.getElementById('ew-role');
    const fIdent = document.getElementById('ew-identifier');
    const fPass = document.getElementById('ew-password');
    const btnCancel = document.getElementById('ew-cancel');

    function openEdit(worker){
        if(!editModal) return;
        fId.value = worker._id;
        fName.value = worker.name || '';
        fPhone.value = worker.phone || '';
        fRole.value = worker.role || 'worker';
        fIdent.value = worker.identifier || '';
        fPass.value = '';
        ewMsg.textContent = '';
        editModal.classList.add('show');
        editModal.classList.remove('hidden');
    }

    function closeEdit(){
        if(!editModal) return;
        editModal.classList.remove('show');
        setTimeout(()=>editModal.classList.add('hidden'),200);
        editForm.reset();
    }

    list?.addEventListener('click', async e=>{
        const btn = e.target.closest('button');
        if(!btn) return;
        const id = btn.getAttribute('data-id');
        
        if(btn.classList.contains('edit')){
            try{
                const r = await fetch('/api/workers');
                const j = await r.json();
                if(j.success){
                    const w = j.workers.find(x=>x._id===id);
                    if(w) openEdit(w); 
                    else toast('Not found', false);
                } else {
                    toast('Load failed', false);
                }
            }catch{ 
                toast('Network error', false); 
            }
            return;
        }
        
        if(btn.classList.contains('delete')){
            if(!confirm('Delete this account?')) return;
            try{
                const r = await fetch(`/api/workers/${id}`, { method:'DELETE' });
                const j = await r.json();
                if(j.success){
                    toast('Deleted');
                    loadWorkers();
                } else {
                    toast(j.error||'Delete failed', false);
                }
            }catch{ 
                toast('Network error', false); 
            }
        }
    });

    editForm?.addEventListener('submit', async ev=>{
        ev.preventDefault();
        ewMsg.textContent = '';
        ewMsg.style.color = '#f07d7d';
        
        const payload = {
            name: fName.value.trim(),
            phone: fPhone.value.trim(),
            role: fRole.value,
            identifier: fIdent.value.trim()
        };
        
        if(fPass.value.trim()){
            if(fPass.value.trim().length < 6){
                ewMsg.textContent = 'Password must be at least 6 characters';
                return;
            }
            payload.password = fPass.value.trim();
        }
        
        if(!payload.name || !payload.identifier){
            ewMsg.textContent = 'Name and identifier required';
            return;
        }
        
        try{
            console.log('[UPDATE] Worker ID:', fId.value);
            console.log('[UPDATE] Payload:', {...payload, password: payload.password ? '***' : 'unchanged'});
            
            const r = await fetch(`/api/workers/${fId.value}`, {
                method:'PATCH',
                headers:{'Content-Type':'application/json'},
                body: JSON.stringify(payload)
            });
            
            const j = await r.json();
            console.log('[UPDATE] Response:', j);
            
            if(j.success){
                ewMsg.style.color = '#66FF99';
                ewMsg.textContent = 'Account updated successfully!';
                toast('Account updated');
                loadWorkers();
                setTimeout(closeEdit, 800);
            } else {
                ewMsg.textContent = j.error || 'Update failed';
                toast(j.error || 'Update failed', false);
            }
        }catch(err){
            console.error('[UPDATE] Error:', err);
            ewMsg.textContent = 'Network error';
            toast('Network error', false);
        }
    });

    btnCancel?.addEventListener('click', closeEdit);
    
    document.addEventListener('keydown', e=>{
        if(e.key==='Escape' && editModal?.classList.contains('show')) closeEdit();
    });
    
    editModal?.addEventListener('click', e=>{
        if(e.target === editModal) closeEdit();
    });

    loadWorkers();
})();