"use strict";

let metadata = {};
let ratings = {};
let contactAddress = "";
let smtpEnabled = false;
const detailsOf = p => metadata[p.pid] || {};
const attributesOf = p => detailsOf(p).attributes || {};
const cleanFilters = () => ({brand:"", min:"", max:"", stock:false, stars:"", traits:{}});
let filterState = cleanFilters();
let filterOpen = false;
const build = read("build", {});
const slots = ["cpu","board","ram","gpu","ssd","psu","case","cooler"];

function average(pid) {
    const row = ratings[pid];
    return row && row.votes ? row.points / row.votes : 0;
}
function ratingLabel(pid) {
    const row = ratings[pid];
    if (!row?.votes) return '<span class="score empty-score">Пока без оценок</span>';
    return '<span class="score">★ '+average(pid).toFixed(1).replace(".",",")+' из 5 · оценок: '+row.votes+'</span>';
}
function productPhoto(p, index=0, lazy=true) {
    const source = detailsOf(p).images?.[index];
    return '<img src="'+E(source || art(p.category))+'" alt="'+E(source ? p.title : "Иллюстрация категории «"+categories[p.category]+"»")+
           '" data-image-category="'+E(p.category)+'" '+(lazy?'loading="lazy"':'')+' referrerpolicy="no-referrer">';
}
document.addEventListener("error", event => {
    const img = event.target;
    if (img instanceof HTMLImageElement && img.dataset.imageCategory) {
        const k = img.dataset.imageCategory;
        delete img.dataset.imageCategory;
        img.alt = "Иллюстрация категории «"+categories[k]+"»";
        img.src = art(k);
        const caption = img.closest(".gallery")?.querySelector("figcaption");
        if (caption) caption.textContent = "Фото модели недоступно · иллюстрация категории";
    }
}, true);

function matchesFilters(p) {
    const f=filterState;
    if (f.brand && detailsOf(p).brand!==f.brand) return false;
    if (f.stock && !p.stock) return false;
    if (f.min && p.price<Number(f.min) || f.max && p.price>Number(f.max)) return false;
    if (f.stars && average(p.pid)<Number(f.stars)) return false;
    return Object.entries(f.traits).every(([k,v])=>!v || String(attributesOf(p)[k])===v);
}
function options(values, selected, all="Все") {
    return '<option value="">'+E(all)+'</option>'+Array.from(new Set(values)).sort((a,b)=>a.localeCompare(b,"ru",{numeric:true}))
        .map(v=>'<option value="'+E(v)+'" '+(v===selected?"selected":"")+'>'+E(v)+'</option>').join("");
}
function filterPanel() {
    const pool=products.filter(p=>!category || p.category===category);
    const f=filterState;
    const groups=new Map();
    if (category) for (const p of pool) {
        for (const [k,v] of Object.entries(attributesOf(p))) {
            if (!groups.has(k)) groups.set(k,new Set());
            if (v!=null && v!=="") groups.get(k).add(String(v));
        }
    }
    const facets=[...groups].filter(([,values])=>values.size>1);
    const control=(name,html)=>'<label class="field">'+E(name)+html+'</label>';
    const active=Boolean(f.brand || f.min || f.max || f.stock || f.stars || Object.keys(f.traits).length);
    return '<details id="filterbox" class="filters panel" '+(filterOpen?"open":"")+'><summary>'+icon("settings")+' Расширенный фильтр'+(active?' · включён':'')+'</summary><form id="filters"><div class="filtergrid">'+
      control("Производитель",'<select name="brand">'+options(pool.map(p=>detailsOf(p).brand).filter(Boolean),f.brand)+'</select>')+
      control("Цена от, ₽",'<input type="number" name="min" min="0" step="1" value="'+E(f.min)+'">')+
      control("Цена до, ₽",'<input type="number" name="max" min="0" step="1" value="'+E(f.max)+'">')+
      control("Рейтинг от",'<select name="stars">'+options(["1","2","3","4","5"],f.stars,"Любой")+'</select>')+
      facets.map(([k,vals])=>control(k,'<select data-trait="'+E(k)+'">'+options([...vals],f.traits[k])+'</select>')).join("")+
      '</div><div class="line"><label><input type="checkbox" name="stock" '+(f.stock?"checked":"")+'> В наличии</label><button class="dark small">Применить</button><button type="button" class="soft small" data-clearfilters>Сбросить</button></div>'+errorbox+'</form></details>';
}
document.addEventListener("toggle",e=>{if(e.target.id==="filterbox") filterOpen=e.target.open},true);

function gallery(p,index=0) {
    const photos=detailsOf(p).images || [];
    const thumb=(src,i)=>'<button type="button" class="thumb '+(i===index?'selected':'')+'" data-gallery="'+i+'" aria-label="Фото '+(i+1)+'">'+productPhoto(p,i)+'</button>';
    return '<figure class="gallery">'+productPhoto(p,index,false)+'<figcaption>'+(photos.length?'Фото модели · '+(index+1)+' / '+photos.length:'Иллюстрация категории')+'</figcaption>'+
      (photos.length>1?'<div class="thumbs">'+photos.map(thumb).join("")+'</div>':'')+'</figure>';
}
async function itemPage(id,version) {
    const p=product(id);
    if (!p) {main.innerHTML=back()+empty("Товар снят с продажи.");return}
    const detail=detailsOf(p);
    const cells=Object.entries(attributesOf(p));
    main.innerHTML=back()+'<div class="split detail"><div id="gallery">'+gallery(p)+'</div><div class="panel"><span class="meta">'+E(categories[p.category])+'</span><h1>'+E(p.title)+'</h1>'+ratingLabel(p.pid)+'<p>'+E(p.specs)+'</p><p class="muted">На складе: '+p.stock+' шт.</p><p class="price"><strong>'+money(p.price)+'</strong></p><div class="line"><button class="primary" data-add="'+E(id)+'" '+(p.stock?"":"disabled")+'>'+icon("cart")+' В корзину</button><button class="soft" data-install="'+E(id)+'" '+(p.stock?"":"disabled")+'>В сборку ПК</button></div></div></div>'+
      '<section class="panel product-section"><h2>Характеристики</h2><dl class="spec-list">'+
      [["Производитель",detail.brand],...cells,...(!cells.length?[["Описание",p.specs]]:[])].filter(([,v])=>v).map(([k,v])=>'<div><dt>'+E(k)+'</dt><dd>'+E(v)+'</dd></div>').join("")+'</dl></section>'+
      '<section id="reviews" class="panel product-section"><h2>Отзывы покупателей</h2><p>Загрузка отзывов…</p></section>';
    let rows;
    try {rows=await api("reviews/"+encodeURIComponent(id))}
    catch(err){if(version===revision)$("#reviews p").textContent=err.message;return}
    if(version!==revision)return;
    const mine=rows.find(row=>row.mine);
    const stars=[1,2,3,4,5].map(v=>'<option value="'+v+'" '+(mine?.stars===v?"selected":"")+'>'+v+' из 5</option>').join("");
    $("#reviews").innerHTML='<h2>Отзывы покупателей</h2>'+ratingLabel(id)+
       (rows.length?rows.map(r=>'<article class="review"><div class="line between"><strong>'+E(r.display_name)+'</strong><span>★ '+r.stars+' / 5</span></div><p>'+E(r.review_text)+'</p><small>'+E(stamp(r.review_date))+'</small></article>').join(""):'<p>Пока нет отзывов. Можно оставить первый.</p>')+
       (user?'<form id="review-form" data-id="'+E(id)+'" class="stack reviewform"><h3>'+(mine?'Изменить свой отзыв':'Оставить отзыв')+'</h3><label class="field">Оценка<select name="stars" required><option value="">Выберите оценку</option>'+stars+'</select></label><label class="field">Ваш опыт использования<textarea maxlength="250" name="text" required rows="3">'+E(mine?.review_text || "")+'</textarea></label>'+errorbox+'<button class="dark fit">Сохранить отзыв</button></form>':
       '<p>'+link("login/item/"+encodeURIComponent(id),"Войти, чтобы оставить отзыв","textlink")+'</p>');
}

function compatibility(selection) {
    const issues=[], unknown=[], passed=[];
    function check(a,b,keyA,keyB,label) {
        if (!selection[a] || !selection[b]) return;
        const left=detailsOf(selection[a]).fit?.[keyA], right=detailsOf(selection[b]).fit?.[keyB];
        const norm=v=>String(v).toUpperCase().replace(/MICROATX|MATX|ΜATX/g,"MICROATX").replace(/[^A-Z0-9]/g,"");
        const list=v=>(Array.isArray(v)?v:[v]).filter(Boolean).map(norm);
        const l=list(left),r=list(right);
        if (!l.length || !r.length) unknown.push(label+" — недостаточно данных");
        else if (!l.some(v=>r.includes(v))) issues.push(label+" — "+[].concat(left).join(", ")+" / "+[].concat(right).join(", "));
        else passed.push(label);
    }
    check("cpu","board","socket","socket","Сокет процессора и платы");
    check("board","ram","ram","ram","Тип памяти платы и модулей");
    check("board","case","form","forms","Формат платы и корпуса");
    check("cpu","cooler","socket","sockets","Крепление охлаждения");
    return {issues,unknown,passed};
}
function selectedParts() {
    return Object.fromEntries(slots.map(k=>[k,product(build[k])]).filter(([k,p])=>p && p.category===k));
}
function selectedTotal(parts) {return Object.values(parts).reduce((s,p)=>s+p.price,0)}
function builderPage() {
    const selected=selectedParts();
    const result=compatibility(selected);
    const lines=slots.map((k,i)=>{
        const cur=selected[k];
        const pool=products.filter(p=>p.category===k && (p.stock>0 || p.pid===cur?.pid));
        return '<article class="buildslot"><div class="slotart">'+(cur?productPhoto(cur):'<img src="'+art(k)+'" alt="">')+'</div><div><label class="field">'+E(categories[k])+'<select data-slot="'+k+'"><option value="">Выбрать компонент</option>'+pool.map(p=>{
            const conflicts=compatibility({...selected,[k]:p}).issues;
            return '<option value="'+E(p.pid)+'" '+(p.pid===cur?.pid?'selected':'')+'>'+E(p.title)+' · '+money(p.price)+(conflicts.length?' · проверьте совместимость':'')+'</option>';
        }).join("")+'</select></label>'+(cur?'<small>'+link("item/"+encodeURIComponent(cur.pid),E(cur.specs),"textlink")+'</small>':'')+'</div></article>';
    });
    const report=(title,lines,cls)=>lines.length?'<div class="'+cls+'"><b>'+title+'</b><ul>'+lines.map(l=>'<li>'+E(l)+'</li>').join("")+'</ul></div>':'';
    main.innerHTML=back()+'<h1 class="pagetitle">Сборка ПК</h1><p class="muted">Выбери комплектующие. Их стоимость и результат проверки появятся в составе сборки.</p><div class="split"><section class="panel">'+lines.join("")+'</section><aside class="panel buildsummary"><h2>Моя сборка</h2><p>Выбрано компонентов: '+Object.keys(selected).length+' из '+slots.length+'</p>'+
      '<p class="price"><strong>'+money(selectedTotal(selected))+'</strong></p>'+report("Требуется замена",result.issues,"mismatch")+report("Проверь вручную",result.unknown,"")+report("Совпадает",result.passed,"matched")+
      '<p class="muted">Мощность БП, разъёмы питания, размеры видеокарты и версия BIOS требуют отдельной проверки.</p>'+
      '<button class="primary" data-addbuild '+(!Object.keys(selected).length||result.issues.length?'disabled':'')+'>'+icon("cart")+' В корзину выбранное</button></aside></div>';
}
function addBuild() {
    const parts=selectedParts(), list=Object.values(parts);
    if(!list.length || compatibility(parts).issues.length)return;
    if(list.some(p=>(cart[p.pid]||0)+1>Math.min(p.stock,99))){toast("Для сборки не хватает товара на складе.");return}
    for(const p of list)cart[p.pid]=(cart[p.pid]||0)+1;
    saveCart();go("cart");
}

function contactSettings() {
    return '<section class="panel"><h2>Почта магазина</h2><form id="contact-settings" class="stack reviewform"><label class="field">Адрес для обратной связи<input type="email" name="email" maxlength="180" value="'+E(contactAddress)+'" placeholder="shop@example.ru"></label><small>Покупатели увидят этот адрес в разделе «Обратная связь».</small>'+errorbox+'<button class="dark fit">Сохранить адрес</button></form></section>';
}
function contactPage() {
    main.innerHTML=back()+'<h1 class="pagetitle">Обратная связь</h1><section class="panel product-section">'+(!contactAddress?'<p>Магазин пока не указал адрес для писем.</p>'+(user?.user_role==="admin"?link("admin/settings","Указать почту магазина","textlink"):""):
      '<h2>Написать магазину</h2><p>Получатель — <a class="textlink" href="mailto:'+E(contactAddress)+'">'+E(contactAddress)+'</a></p><form id="feedback-form" class="stack reviewform">'+(smtpEnabled?field("Ваша почта для ответа","email","email",'maxlength="180" value="'+E(user?.email || "")+'"'):"")+field("Тема","subject","text",'maxlength="120"')+'<label class="field">Сообщение<textarea name="message" rows="5" maxlength="1800" required></textarea></label>'+(smtpEnabled?"":"<small>Откроется черновик в твоём почтовом приложении. Проверь текст и нажми «Отправить».</small>")+errorbox+'<button class="dark fit">'+(smtpEnabled?"Отправить письмо":"Открыть письмо")+'</button></form>')+'</section>';
}
document.addEventListener("click", e=>{
    const el=e.target.closest("button");if(!el)return;
    if(el.hasAttribute("data-clearfilters")){filterState=cleanFilters();visible=12;catalogPage(location.hash!=="#products")}
    if(el.dataset.gallery!==undefined){const p=product(decodeURIComponent(location.hash.slice(6)));if(p)$("#gallery").innerHTML=gallery(p,Number(el.dataset.gallery))}
    if(el.dataset.install){const p=product(el.dataset.install);if(p){build[p.category]=p.pid;localStorage.setItem("gs-build",JSON.stringify(build));go("builder")}}
    if(el.hasAttribute("data-addbuild"))addBuild();
});
document.addEventListener("change",e=>{
    if(!e.target.dataset.slot)return;
    build[e.target.dataset.slot]=e.target.value;
    localStorage.setItem("gs-build",JSON.stringify(build));builderPage();
});
document.addEventListener("submit",async e=>{
    const f=e.target;
    if(!["filters","review-form","contact-settings","feedback-form"].includes(f.id))return;
    e.preventDefault();
    const fields=Object.fromEntries(new FormData(f));
    if(f.id==="filters"){
        if(fields.min && fields.max && Number(fields.min)>Number(fields.max)){f.querySelector(".err").textContent="Цена «от» больше цены «до».";return}
        filterState={brand:fields.brand,min:fields.min,max:fields.max,stock:Boolean(fields.stock),stars:fields.stars,
            traits:Object.fromEntries([...f.querySelectorAll("[data-trait]")].filter(x=>x.value).map(x=>[x.dataset.trait,x.value]))};
        visible=12;filterOpen=true;go("products");return;
    }
    if(f.id==="feedback-form" && !smtpEnabled){
        location.href="mailto:"+encodeURIComponent(contactAddress).replace("%40","@")+"?subject="+encodeURIComponent(fields.subject)+"&body="+encodeURIComponent(fields.message);return;
    }
    const btn=f.querySelector("button");btn.disabled=true;
    try{
        if(f.id==="feedback-form"){
            await api("feedback","POST",fields);f.reset();toast("Почтовый сервер принял письмо");
        }else if(f.id==="review-form"){
            await api("reviews/"+encodeURIComponent(f.dataset.id),"POST",{stars:Number(fields.stars),text:fields.text});
            await loadCatalog();await route();toast("Отзыв сохранён");
        }else{
            const data=await api("admin/contact","PUT",{email:fields.email.trim()});
            contactAddress=data.email;toast("Адрес сохранён");
        }
    }catch(err){f.querySelector(".err").textContent=err.message}
    finally{btn.disabled=false}
});
async function startShop() {
    const response=await fetch("/static/details.json");
    if(!response.ok)throw Error("Не удалось загрузить характеристики");
    metadata=await response.json();
    await refreshShop();await route();
}
startShop().catch(()=>main.innerHTML='<p class="panel">Не удалось загрузить магазин. Проверьте запуск сервера и наличие файла static/details.json.</p>');
