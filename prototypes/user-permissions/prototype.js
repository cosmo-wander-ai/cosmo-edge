'use strict'
const $ = id => document.getElementById(id)
const esc = value => String(value).replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))
const preview = '实时预览', events = '事件中心', management = '用户管理'
const pages = ['运行总览', preview, '图片分析', '视频接入', '场景任务', events, '模型仓库', '人脸底库', '工服底库', '数据对接', '音频管理', '网络音柱', '联动管理', '系统设置', '网络设置', '系统维护', '个性化设置']
const channels = ['园区东门','办公楼大厅','地下车库','仓库入口','园区西门','装卸区']
const submenus = ['检测/分析','人脸人体','车辆分析','计数统计']
const key = 'cosmoedge.permission-review.v1'
const initial = [
  {id:'admin',name:'系统管理员'},
  {id:'day_shift',name:'日班值守员',pages:[preview,events],channels:channels.slice(0,3),subs:submenus.slice(0,2)},
  {id:'parking',name:'停车场巡检员',pages:[events],channels:[channels[2]],subs:[submenus[2]]},
  {id:'night_shift',name:'夜班值守员',pages:[preview],channels:channels.slice(3),subs:[]}
]
let users = initial
try { users = JSON.parse(localStorage.getItem(key)) || initial } catch {}
let current = 'admin', page = management, sub = '', channel = '', query = '', timer
const user = () => users.find(u => u.id === current)
const admin = () => current === 'admin'
const rights = (type, all) => admin() ? all : user()[type]
const visiblePages = () => rights('pages', pages).filter(p => p !== events || rights('subs',submenus).length)
const button = (label,act,arg='',cls='') => '<button type="button" class="'+cls+'" data-act="'+act+'" data-arg="'+esc(arg)+'">'+esc(label)+'</button>'
const empty = msg => '<div class="empty">'+msg+'</div>'
const badge = isAdmin => '<span class="badge '+(isAdmin?'admin':'')+'">'+(isAdmin?'管理员':'普通用户')+'</span>'
function tell(msg){
  $('toast').textContent=msg; $('toast').hidden=false
  clearTimeout(timer); timer=setTimeout(()=> $('toast').hidden=true,2300)
}
function persist(){
  try {localStorage.setItem(key,JSON.stringify(users))} catch {tell('当前浏览器仅在本次打开期间保存修改')}
}
function modal(html, drawer=false){
  const d=$('dialog')
  d.className=drawer?'drawer':''; d.innerHTML=html
  if(!d.open)d.showModal()
}
function visit(next){
  page=next; sub=rights('subs',submenus)[0] || ''; channel=''; query=''
  render()
}
function switchTo(id){
  current=id
  if($('dialog').open)$('dialog').close()
  visit(admin()?management:visiblePages().includes(preview)?preview:visiblePages()[0] || '')
}
function render(){
  $('menu').hidden=true; $('account').setAttribute('aria-expanded','false')
  $('account').innerHTML='<span class="avatar">'+esc(user().name.slice(0,1))+'</span>'+esc(current)+' ⌄'
  const visible=visiblePages()
  const group=(name,items)=>items.length?'<div class="caption">'+name+'</div>'+items.map(p=>button(p,'visit',p,page===p?'active':'')).join(''):''
  $('nav').innerHTML=group('业务工作台',visible.filter(p=>[preview,events].includes(p)))+
    group('系统管理',admin()?[management]:[])+
    (visible.some(p=>![preview,events].includes(p))?'<details><summary class="caption">其他已授权页面</summary>'+visible.filter(p=>![preview,events].includes(p)).map(p=>button(p,'visit',p)).join('')+'</details>':'')
  $('crumb').textContent=(page===management?'系统管理':'业务工作台')+'　/　'+(page||'我的工作台')
  if(page===management && admin())return renderUsers()
  if(page===events || page===preview)return renderData()
  $('main').innerHTML='<h1>'+esc(page||'我的工作台')+'</h1><div class="panel">'+empty(page?'此页仅演示菜单可见性':'当前账号尚未获授可访问的页面')+'</div>'
}
function rows(){
  const matched=users.filter(u=>(u.name+' '+u.id).toLowerCase().includes(query.toLowerCase().trim()))
  return matched.map(u=>{
    const a=u.id==='admin'
    return '<tr><td><strong>'+esc(u.name)+'</strong><small>'+esc(u.id)+'</small></td><td>'+badge(a)+'</td><td>'+(a?'全部页面':u.pages.length+' 个页面')+'</td><td>'+(a?'全部通道':u.channels.length+' 个通道')+'</td><td>'+button('查看','detail',u.id,'link')+(a?'':button('编辑','edit',u.id,'link')+button('预览身份','switch',u.id,'link')+button('删除','delete',u.id,'link danger'))+'</td></tr>'
  }).join('') || '<tr><td colspan="5">'+empty('没有匹配的用户')+'</td></tr>'
}
function renderUsers(){
  const stats=[['用户总数',users.length],['管理员',1],['普通用户',users.length-1]]
  $('main').innerHTML='<div class="title"><div><h1>用户管理</h1><p>管理平台账号，配置页面、事件子菜单和通道访问范围。</p></div>'+button('＋ 新增用户','new','','primary')+'</div><div class="stats">'+stats.map(([k,v])=>'<div class="stat"><span class="muted">'+k+'</span><b>'+v+'</b></div>').join('')+'</div><div class="panel"><div class="toolbar"><h2>用户列表</h2><input id="search" type="search" aria-label="搜索用户" placeholder="搜索姓名或账号" value="'+esc(query)+'"></div><table><thead><tr><th>用户 / 账号</th><th>角色</th><th>页面权限</th><th>通道权限</th><th>操作</th></tr></thead><tbody id="rows">'+rows()+'</tbody></table></div>'
  $('search').oninput=e=>{query=e.target.value; $('rows').innerHTML=rows()}
}
function renderData(){
  const allowed=rights('channels',channels)
  const filtered=allowed.filter(c=>!channel || channel===c)
  const tabs=page===events?'<div class="tabs">'+rights('subs',submenus).map(s=>button(s,'sub',s,s===sub?'active':'')).join('')+'</div>':'<h2>通道画面</h2>'
  const selector='<label>通道 <select id="channel"><option value="">全部可见通道</option>'+allowed.map(c=>'<option '+(c===channel?'selected':'')+'>'+c+'</option>').join('')+'</select></label>'
  const data=page===preview?'<div class="tiles">'+filtered.map(c=>'<div class="tile"><small>●　模拟预览</small><b>'+c+'</b></div>').join('')+'</div>':'<table><thead><tr><th>发生时间</th><th>事件类型</th><th>通道</th></tr></thead><tbody>'+filtered.map(c=>'<tr><td>09:'+String(42-channels.indexOf(c)*3)+'</td><td>'+['区域入侵','人员出现','车辆经过','客流计数'][submenus.indexOf(sub)]+'</td><td>'+c+'</td></tr>').join('')+'</tbody></table>'
  $('main').innerHTML='<h1>'+page+'</h1><p>当前账号可见 '+allowed.length+' 个通道 · 演示数据</p><div class="panel"><div class="toolbar">'+tabs+selector+'</div>'+(allowed.length?data:empty('尚未分配可见通道'))+'</div>'
  $('channel').onchange=e=>{channel=e.target.value;renderData()}
}
function group(title,name,opts,selected){
  return '<fieldset id="group-'+name+'"><legend>'+title+'</legend><div class="checks">'+opts.map(p=>'<label><input type="checkbox" name="'+name+'" value="'+p+'" '+(selected.includes(p)?'checked':'')+'>'+p+'</label>').join('')+'</div></fieldset>'
}
function edit(u){
  const fresh=!u
  u ||= {id:'',name:'',pages:[],subs:[],channels:[]}
  modal('<h2>'+(fresh?'新增用户':'编辑用户')+'</h2><form id="editor"><label class="field">登录账号<input name="id" required maxlength="32" pattern="[A-Za-z0-9_]+" title="使用英文字母、数字或下划线" value="'+esc(u.id)+'" '+(fresh?'':'readonly')+'></label><label class="field">显示名称<input name="name" required maxlength="30" value="'+esc(u.name)+'"></label>'+group('页面权限','pages',pages,u.pages)+group('事件中心子菜单','subs',submenus,u.subs)+group('可见通道','channels',channels,u.channels)+'<small>通道权限同时作用于实时预览和事件中心。</small><footer>'+button('取消','close')+'<button class="primary">保存</button></footer></form>',true)
  const form=$('editor'), eventPage=form.querySelector('input[value="事件中心"]')
  const sync=()=>{$('group-subs').disabled=!eventPage.checked}
  sync(); eventPage.onchange=sync
  form.onsubmit=e=>{
    e.preventDefault()
    const data=new FormData(form), id=data.get('id'), name=data.get('name').trim()
    if(!name)return tellError(form.elements.namedItem('name'),'请输入显示名称')
    if(fresh && users.some(entry=>entry.id.toLowerCase()===id.toLowerCase()))return tellError(form.elements.namedItem('id'),'账号已存在')
    if(eventPage.checked && !data.getAll('subs').length)return tellError(eventPage,'请选择至少一个事件中心子菜单，或取消事件中心权限')
    const updated={id,name,pages:data.getAll('pages'),subs:data.getAll('subs'),channels:data.getAll('channels')}
    users=fresh?[...users,updated]:users.map(v=>v.id===id?updated:v)
    persist(); $('dialog').close(); renderUsers(); tell('已保存用户信息和权限')
  }
}
function tellError(input,msg){
  input.setCustomValidity(msg);input.reportValidity();input.setCustomValidity('')
}
function detail(u){
  const a=u.id==='admin'
  const line=(title,value)=>'<div class="field"><b>'+title+'</b><p>'+esc(value)+'</p></div>'
  modal('<h2>'+esc(u.name)+'</h2><p>'+esc(u.id)+'</p>'+badge(a)+line('页面权限',a?'全部页面':u.pages.join('、')||'无')+line('事件中心子菜单',a?'全部子菜单':u.subs.join('、')||'无')+line('通道权限',a?'全部通道':u.channels.join('、')||'无')+'<footer>'+button('关闭','close')+'</footer>')
}
$('account').onclick=()=>{
  $('menu').hidden=!$('menu').hidden
  $('account').setAttribute('aria-expanded',String(!$('menu').hidden))
  $('menu').innerHTML='<div class="toolbar">'+esc(user().name)+badge(admin())+'</div>'+button('我的权限','detail',current)+(admin()?button('用户管理','visit',management):button('结束身份预览','switch','admin'))+button('修改密码','accountDemo','修改密码')+button('重置使用引导','accountDemo','重置使用引导')+button('退出登录','logout')
}
document.addEventListener('click',e=>{
  const b=e.target.closest('[data-act]')
  if(!e.target.closest('#account,#menu') || b){$('menu').hidden=true;$('account').setAttribute('aria-expanded','false')}
  if(!b)return
  const {act,arg}=b.dataset, u=users.find(v=>v.id===arg)
  switch(act){
    case 'visit':visit(arg);break
    case 'sub':sub=arg;renderData();break
    case 'new':if(admin())edit();break
    case 'edit':if(admin() && u.id!=='admin')edit(u);break
    case 'detail':detail(u);break
    case 'switch':switchTo(arg);break
    case 'close':$('dialog').close();break
    case 'delete':if(admin() && u.id!=='admin')modal('<h2>删除用户？</h2><p>将删除「'+esc(u.name)+'」的演示账号及全部授权。</p><footer>'+button('取消','close')+button('确认删除','remove',arg,'danger')+'</footer>');break
    case 'remove':if(admin() && arg!=='admin'){users=users.filter(v=>v.id!==arg);persist();$('dialog').close();renderUsers();tell('用户已删除')}break
    case 'accountDemo':tell('已选择“'+arg+'”（账号菜单演示）');break
    case 'logout':modal('<h2>已退出演示账号</h2><p>选择身份，重新进入评审原型。</p><div class="field">'+users.map(v=>button(v.name+' · '+v.id,'switch',v.id)).join('')+'</div>');break
  }
})
render()
