"use strict";
const $ = s => document.querySelector(s);
const main = $("#main");
const ink = {
 grid:'<rect x="3" y="3" width="7" height="7" rx="1"/><rect x="14" y="3" width="7" height="7" rx="1"/><rect x="3" y="14" width="7" height="7" rx="1"/><rect x="14" y="14" width="7" height="7" rx="1"/>',
 search:'<circle cx="10" cy="10" r="6.8"/><path d="m15 15 6 6"/>',
 user:'<circle cx="12" cy="8" r="4"/><path d="M4 21c0-8 16-8 16 0"/>',
 cart:'<path d="M2 3h3l3 12h11l3-9H6"/><circle cx="9" cy="20" r="1"/><circle cx="18" cy="20" r="1"/>',
 arrow:'<path d="M4 12h16m-6-6 6 6-6 6"/>',back:'<path d="M20 12H4m6-6-6 6 6 6"/>',
 plus:'<path d="M12 5v14M5 12h14"/>',settings:'<path d="M3 7h18M3 17h18"/><circle cx="8" cy="7" r="2.5" fill="currentColor"/><circle cx="16" cy="17" r="2.5" fill="currentColor"/>'
};
const icon = k => '<svg class="icon" aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round">'+ink[k]+'</svg>';
document.querySelectorAll("[data-icon]").forEach(el=>el.outerHTML=icon(el.dataset.icon));
const escapeHtml = str => String(str??"").replace(/[&<>"']/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
const E=escapeHtml;
const money=n=>new Intl.NumberFormat("ru-RU").format(n)+" ₽";
const read=(key,fallback)=>{try{return JSON.parse(localStorage.getItem("gs-"+key))??fallback}catch{return fallback}};
let cart=read("cart",{}), categories={}, products=[], user=null, category="", sort="default", search="", visible=12, admin=null, revision=0, toastTimer;
const product=id=>products.find(p=>p.pid===id);
const art=k=>"/static/art/"+(Object.hasOwn(categories,k)?k:"cpu")+".webp";
const pic = p => productPhoto(p);
const link=(href,label,cls="")=>'<a href="#'+E(href)+'" class="'+cls+'">'+label+'</a>';
const back=()=>link("catalog",icon("back")+"В каталог","crumb");
const empty=(msg,href="catalog",label="Открыть каталог")=>'<div class="panel emptystate"><p>'+E(msg)+'</p>'+link(href,E(label),"btn dark fit")+'</div>';
const field=(label,name,type="text",options="")=>'<label class="field">'+label+'<input name="'+name+'" type="'+type+'" '+options+' required></label>';
const errorbox='<p class="err" role="alert"></p>';
function toast(message){$("#toast").textContent=message;clearTimeout(toastTimer);toastTimer=setTimeout(()=>$("#toast").textContent="",2800)}
async function api(path, method="GET", data){
  const response=await fetch("/api/"+path,{method,headers:{"Content-Type":"application/json","X-Greenstore":"1"},body:data===undefined?undefined:JSON.stringify(data)});
  if(!response.ok){
    let message="Ошибка сервера. Проверьте соединение и повторите попытку.";
    try{const d=(await response.json()).detail;if(typeof d==="string")message=d;else if(Array.isArray(d))message="Проверьте заполненные поля."}catch{}
    const err=new Error(message);err.status=response.status;throw err;
  }
  return response.json();
}
async function loadCatalog(){const c=await api("catalog");categories=c.categories;products=c.products;contactAddress=c.contact;smtpEnabled=c.smtp;ratings=Object.fromEntries(c.ratings.map(r=>[r.pid,r]))}
function nav(){
 const count=Object.values(cart).reduce((s,q)=>s+q,0);
 $("#nav").innerHTML=(user?.user_role==="admin"?link("admin",icon("settings")+'<span class="navtext">Управление</span>'):"")+link(user?"account":"login",icon("user")+'<span class="navtext">'+(user?"Кабинет":"Войти")+'</span>')+link("cart",icon("cart")+'<span class="navtext">Корзина</span>'+(count?'<b class="badge">'+count+'</b>':""));
 [...$("#nav").children].forEach(a=>a.setAttribute("aria-label",a.textContent.trim()));
}
function saveCart(){localStorage.setItem("gs-cart",JSON.stringify(cart));localStorage.removeItem("gs-key");nav()}
function setQuantity(pid,amount){
 const p=product(pid);
 if(amount<=0){delete cart[pid]}else if(!p||amount>Math.min(p.stock,99)){toast("Достигнут доступный остаток");return false}else{cart[pid]=amount}
 saveCart();return true;
}
function card(p){return '<article class="card">'+link("item/"+encodeURIComponent(p.pid),pic(p),"picture")+'<div class="cardbody"><span class="meta">'+E(categories[p.category])+'</span><h3>'+link("item/"+encodeURIComponent(p.pid),E(p.title))+'</h3>'+ratingLabel(p.pid)+'<p>'+E(p.specs)+'</p><div class="cardfoot"><strong class="price">'+money(p.price)+'</strong><button class="add" data-add="'+E(p.pid)+'" aria-label="В корзину — '+E(p.title)+'" '+(p.stock>0?"":"disabled")+'>'+icon("cart")+'</button></div>'+(p.stock===0?'<small>Нет в наличии</small>':'')+'</div></article>'}
function catalogPage(hero){
 const shown=products.filter(matchesFilters).filter(p=>(!category||p.category===category)&&(!search||(p.title+" "+p.specs+" "+categories[p.category]).toLowerCase().includes(search.toLowerCase())));
 if(sort==="rating")shown.sort((a,b)=>average(b.pid)-average(a.pid));
 if(sort==="asc")shown.sort((a,b)=>a.price-b.price);if(sort==="desc")shown.sort((a,b)=>b.price-a.price);
 const chip=(k,n)=>'<button class="chip '+(k===category?"on":"")+'" aria-pressed="'+(k===category)+'" data-cat="'+k+'">'+(!k?icon("grid"):"")+E(n)+'</button>';
 main.innerHTML=(hero?'<section class="hero"><img src="/static/art/hero.webp" alt=""><div class="heroin"><h1>Собери свой <em>ПК.</em></h1><p>От процессора до корпуса — всё для твоей следующей сборки.</p>'+link("builder","Собрать компьютер "+icon("arrow"),"btn primary fit")+'</div></section>':'')+'<section class="categories" aria-label="Категории"><div class="chips">'+chip("","Все товары")+Object.entries(categories).map(([k,v])=>chip(k,v)).join("")+'</div></section>'+filterPanel()+'<section><div class="sectionhead"><div class="line"><h2>'+E(category?categories[category]:"Каталог")+'</h2><small>'+shown.length+' поз.</small></div><select class="sort" id="sort" aria-label="Сортировка"><option value="default">По умолчанию</option><option value="asc">Сначала дешевле</option><option value="desc">Сначала дороже</option><option value="rating">По рейтингу</option></select></div>'+(search?'<p class="searchlabel">Поиск по запросу «'+E(search)+'» <button class="soft small" data-reset>Сбросить поиск</button></p>':'')+(shown.length?'<div class="grid">'+shown.slice(0,visible).map(card).join("")+'</div>':'<p class="panel">Товаров по этому запросу пока нет.</p>')+(shown.length>visible?'<div class="pagination"><button class="soft" data-more>Показать ещё</button></div>':'')+'</section>';
 $("#sort").value=sort;
}
function authPage(reg,next){
 const destination = next==="checkout" ? "checkout" : (next && /^item\/[a-zA-Z0-9-]+$/.test(next) ? next : "account");
 if(user){location.hash=destination;return}
 const tail=destination==="account"?"":"/"+destination;
 main.innerHTML=back()+'<section class="panel auth"><h1>'+(reg?"Регистрация":"Вход")+'</h1><form id="auth" class="stack" data-mode="'+(reg?"register":"login")+'" data-next="'+E(destination)+'">'+(reg?field("Имя","name","text",'autocomplete="name" maxlength="80"'):"")+field("Электронная почта","email","email",'autocomplete="email" maxlength="180"')+field(reg?"Пароль (от 8 символов)":"Пароль","password","password",'autocomplete="'+(reg?"new-password":"current-password")+'" maxlength="128" minlength="'+(reg?8:1)+'"')+errorbox+'<button class="dark">'+(reg?"Создать аккаунт":"Войти")+'</button></form><small>'+(reg?"Уже есть аккаунт? ":"Впервые здесь? ")+link((reg?"login":"register")+tail,reg?"Войти":"Зарегистрироваться")+'</small></section>';
}
function basket(checkout){
 const entries=Object.entries(cart);
 if(!entries.length){main.innerHTML=back()+'<h1 class="pagetitle">Корзина</h1>'+empty("Корзина пока пуста.");return}
 if(checkout&&!user){location.hash="login/checkout";return}
 let total=0,invalid=false;
 const rows=entries.map(([id,q])=>{
   const p=product(id), valid=p&&p.stock>=q;
   if(!valid)invalid=true;if(p)total+=p.price*q;
   return '<div class="cartrow">'+(p?pic(p):'<span></span>')+'<div><h3>'+E(p?.title||"Товар снят с продажи")+'</h3><small>'+(p?money(p.price)+" за шт.":"")+'</small>'+(!valid?'<p class="err">Доступно: '+(p?.stock||0)+' шт.</p>':'')+(checkout?'<p>'+q+' шт.</p>':'<div class="qty"><button data-qty="-1" data-id="'+E(id)+'" aria-label="Уменьшить количество">−</button>'+q+'<button data-qty="1" data-id="'+E(id)+'" aria-label="Увеличить количество">+</button><button class="soft small" data-del="'+E(id)+'">Убрать</button></div>')+'</div><strong>'+(p?money(p.price*q):"—")+'</strong></div>'
 }).join("");
 main.innerHTML=(checkout?link("cart",icon("back")+"В корзину","crumb"):back())+'<h1 class="pagetitle">'+(checkout?"Оформление заказа":"Корзина")+'</h1><div class="split"><div class="panel">'+rows+'</div><aside class="panel"><h2>'+(checkout?"Доставка":"Ваш заказ")+'</h2><div class="line between summary"><span>Итого</span><strong>'+money(total)+'</strong></div>'+(invalid?'<p class="err">Обновите состав корзины.</p>'+link("cart","Редактировать","textlink"):checkout?'<form id="checkout" class="stack">'+field("Получатель","recipient","text",'autocomplete="name" minlength="2" maxlength="80" value="'+E(user.display_name)+'"')+field("Телефон","phone","tel",'autocomplete="tel" minlength="7" maxlength="32"')+field("Адрес доставки","address","text",'autocomplete="street-address" minlength="5" maxlength="240"')+'<small>Оплата при получении.</small>'+errorbox+'<button class="primary">Подтвердить заказ</button></form>':link(user?"checkout":"login/checkout","Оформить заказ "+icon("arrow"),"btn primary"))+'</aside></div>';
}
const stamp=s=>new Date(s).toLocaleString("ru-RU",{day:"numeric",month:"long",year:"numeric",hour:"2-digit",minute:"2-digit"});
function orderCard(o,manage=false){
 const next=manage?admin.statuses[admin.statuses.indexOf(o.order_status)+1]:null;
 return '<article class="order"><details><summary><b>Заказ № '+E(o.oid.slice(0,8).toUpperCase())+'</b> · '+money(o.total)+' · <span class="status">'+E(o.order_status)+'</span></summary><p class="muted">'+E(stamp(o.created_at))+'</p><ul>'+o.items.map(i=>'<li>'+E(i.item_name)+' — '+i.quantity+' × '+money(i.unit_price)+'</li>').join("")+'</ul><p>'+E(o.recipient)+' · '+E(o.phone)+'</p><p>'+E(o.address)+'</p></details>'+(next?'<p><button class="soft small" data-status="'+E(o.oid)+'" data-next="'+E(next)+'">Перевести в статус «'+E(next)+'»</button></p>':'')+'</article>';
}
function accountPage(list,done){
 main.innerHTML=back()+(done?'<div class="panel"><h2>Заказ принят</h2><p>Номер заказа — <strong>'+E(done.slice(0,8).toUpperCase())+'</strong>. Статус можно посмотреть в личном кабинете.</p></div>':'')+'<div class="sectionhead"><h1 class="pagetitle">Личный кабинет</h1><button class="soft small" data-logout>Выйти</button></div><p>'+E(user.display_name)+' · '+E(user.email)+'</p><h2>Мои заказы</h2><div class="stack">'+(list.length?list.map(o=>orderCard(o)).join(""):empty("Здесь появятся оформленные заказы."))+'</div>';
}
const prodFields=p=>({category:p.category,title:p.title,specs:p.specs,price:p.price,stock:p.stock,active:p.active});
function editor(id){
 const p=admin.products.find(v=>v.pid===id);
 if(id&&id!=="new"&&!p){main.innerHTML=empty("Товар не найден.","admin","Назад");return}
 main.innerHTML=link("admin",icon("back")+"К товарам","crumb")+'<div class="panel"><h2>'+(p?"Редактирование товара":"Добавление товара")+'</h2><form id="editor" class="formgrid" data-id="'+E(p?.pid||"")+'"><label class="field">Категория<select name="category">'+Object.entries(categories).map(([k,v])=>'<option value="'+k+'" '+(p?.category===k?"selected":"")+'>'+E(v)+'</option>').join("")+'</select></label>'+field("Название","title","text",'maxlength="160" value="'+E(p?.title)+'"')+field("Характеристики","specs","text",'maxlength="250" value="'+E(p?.specs)+'"')+field("Цена, ₽","price","number",'min="1" max="10000000" value="'+E(p?.price)+'"')+field("Остаток, шт.","stock","number",'min="0" max="1000000" value="'+E(p?.stock??0)+'"')+'<label class="field">Видимость<select name="active"><option value="1">В каталоге</option><option value="0" '+(p?.active===0?'selected':'')+'>Скрыт</option></select></label>'+errorbox+'<button class="primary span2">Сохранить товар</button></form></div>';
}
function adminPage(tab,id){
 if(tab==="edit"){editor(id);return}
 const rows=admin.products.map(p=>'<tr><td>'+E(p.title)+'</td><td>'+E(categories[p.category])+'</td><td>'+money(p.price)+'</td><td>'+p.stock+'</td><td>'+(p.active?"В каталоге":"Скрыт")+'</td><td>'+link("admin/edit/"+p.pid,"Изменить","textlink")+'</td></tr>').join("");
 const tabs=[["products","Товары"],["orders","Заказы"],["users","Пользователи"],["settings","Обратная связь"]];
 main.innerHTML=back()+'<h1 class="pagetitle">Панель администратора</h1><nav class="subnav">'+tabs.map(([k,v])=>link("admin/"+k,v,k===tab?"on":"")).join("")+'</nav>'+(tab==="settings"?contactSettings():tab==="orders"?'<div class="stack">'+(admin.orders.length?admin.orders.map(o=>orderCard(o,true)).join(""):'<p class="panel">Заказов пока нет.</p>')+'</div>':tab==="users"?'<div class="panel tablebox"><table><tr><th>Имя</th><th>Почта</th><th>Роль</th></tr>'+admin.users.map(u=>'<tr><td>'+E(u.display_name)+'</td><td>'+E(u.email)+'</td><td>'+(u.uid===user.uid?"Администратор (вы)":'<select class="rowselect" aria-label="Роль '+E(u.display_name)+'" data-role="'+E(u.uid)+'"><option value="customer">Покупатель</option><option value="admin" '+(u.user_role==="admin"?"selected":"")+'>Администратор</option></select>')+'</td></tr>').join("")+'</table></div>':'<div class="panel"><div class="line between"><h2>Товары ('+admin.products.length+')</h2>'+link("admin/edit/new",icon("plus")+"Добавить товар","btn primary small")+'</div><div class="tablebox"><table><tr><th>Название</th><th>Категория</th><th>Цена</th><th>Остаток</th><th>Видимость</th><th></th></tr>'+rows+'</table></div></div>');
}
async function route(){
 const version=++revision;
 const [page,a,b]=location.hash.slice(1).split("/");
 document.querySelectorAll(".shopmenu a").forEach(el=>{
   const active=el.hash==="#"+page || el.hash==="#products" && (!page || page==="catalog" || page==="item");
   if(active)el.setAttribute("aria-current","page");else el.removeAttribute("aria-current");
 });
 try{
   if(["account","ordered","admin"].includes(page)){
     if(!user){location.hash="login";return}
     if(page==="admin"){const result=await api("admin");if(version!==revision)return;admin=result;adminPage(a||"products",b)}
     else{const result=await api("orders");if(version!==revision)return;accountPage(result,page==="ordered"&&result.some(o=>o.oid===a)?a:null)}
   }else if(page==="login"||page==="register")authPage(page==="register",a==="item" && b ? "item/"+b : a);
   else if(page==="item")await itemPage(decodeURIComponent(a||""),version);
   else if(page==="builder")builderPage();
   else if(page==="contact")contactPage();
   else if(page==="cart"||page==="checkout")basket(page==="checkout");
   else catalogPage(!page||page==="catalog");
 }catch(err){if(version===revision)main.innerHTML=back()+empty(err.message)}
}
function go(page){if(location.hash==="#"+page)route();else location.hash=page}
async function refreshShop(){await loadCatalog();user=await api("me");nav()}
$("#searchbar").addEventListener("submit",e=>{e.preventDefault();search=$("#q").value.trim();category="";filterState=cleanFilters();visible=12;go("products")});
document.addEventListener("click",async e=>{
 const el=e.target.closest("button,a");if(!el)return;
 if(el.matches('a[href="#catalog"]')){category="";search="";$("#q").value="";filterState=cleanFilters();visible=12;if(location.hash==="#catalog")route()}
 if(el.hasAttribute("data-cat")){category=el.dataset.cat;filterState.traits={};visible=12;go("products")}
 if(el.hasAttribute("data-more")){visible+=12;catalogPage(location.hash!=="#products")}
 if(el.hasAttribute("data-reset")){search="";$("#q").value="";go("products")}
 if(el.dataset.add){const id=el.dataset.add;if(setQuantity(id,(cart[id]||0)+1))toast("Товар добавлен в корзину")}
 if(el.dataset.qty){const id=el.dataset.id;if(setQuantity(id,cart[id]+Number(el.dataset.qty)))basket(false)}
 if(el.dataset.del){setQuantity(el.dataset.del,0);basket(false)}
 try{
   if(el.hasAttribute("data-logout")){await api("logout","POST");user=null;cart={};saveCart();go("catalog")}
   if(el.dataset.status){el.disabled=true;await api("admin/orders/"+el.dataset.status,"PUT",{status:el.dataset.next});await route()}
 }catch(err){toast(err.message);el.disabled=false}
});
document.addEventListener("change",async e=>{
 const el=e.target;
 if(el.id==="sort"){sort=el.value;catalogPage(location.hash!=="#products")}
 if(el.dataset.role){try{await api("admin/users/"+el.dataset.role,"PUT",{role:el.value});toast("Роль изменена")}catch(err){toast(err.message)}await route()}
});
document.addEventListener("submit",async e=>{
 const f=e.target;if(!["auth","checkout","editor"].includes(f.id))return;e.preventDefault();
 const btn=f.querySelector("button");if(btn.disabled)return;btn.disabled=true;
 const data=Object.fromEntries(new FormData(f));const err=f.querySelector(".err");err.textContent="";
 try{
   if(f.id==="auth"){await api(f.dataset.mode,"POST",data);await refreshShop();go(f.dataset.next)}
   if(f.id==="editor"){
     ["stock","price","active"].forEach(k=>data[k]=Number(data[k]));const id=f.dataset.id;
     await api("admin/products"+(id?"/"+id:""),id?"PUT":"POST",id?{previous:prodFields(admin.products.find(p=>p.pid===id)),current:data}:data);
     await loadCatalog();go("admin/products");toast("Товар сохранён");
   }
   if(f.id==="checkout"){
     let key=read("key",null);
     if(!key){key=crypto.randomUUID();localStorage.setItem("gs-key",JSON.stringify(key))}
     const items=Object.entries(cart).map(([pid,quantity])=>({pid,quantity,price:product(pid).price}));
     const result=await api("orders","POST",{...data,items,request_key:key});
     cart={};saveCart();go("ordered/"+result.oid);await loadCatalog();
   }
 }catch(ex){
   if(f.id==="checkout"&&ex.status===409){await loadCatalog();go("cart");toast(ex.message)}
   else{err.textContent=ex.message}
 }finally{btn.disabled=false}
});
window.addEventListener("hashchange",()=>{route();window.scrollTo(0,0)});
