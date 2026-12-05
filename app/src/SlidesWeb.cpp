#include "SlidesWeb.hpp"

#include "Engine.hpp"

#include <QBuffer>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QSettings>
#include <QUrl>

namespace {

const char *const Html = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1, user-scalable=no">
<meta name="theme-color" content="#23262E">
<title>obsMix Slides</title>
<style>
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;height:100%;background:#23262E;color:#E9ECF2;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
body{display:flex;flex-direction:column;padding:10px;gap:10px;user-select:none}
header{display:flex;align-items:center;gap:8px}
select{flex:1;font-size:16px;padding:8px;border-radius:8px;border:none;background:#343945;color:#E9ECF2}
.tally{font-size:12px;font-weight:700;padding:5px 9px;border-radius:6px;background:#3F4553}
.tally.air{background:#DC2626;color:#fff}.tally.prv{background:#16A34A;color:#fff}
main{display:flex;flex-direction:column;gap:8px;min-height:0}
.now{width:100%;aspect-ratio:16/9;max-height:52vh;display:flex;align-items:center;justify-content:center;background:#000;border-radius:10px;overflow:hidden;position:relative}
.now img{width:100%;height:100%;object-fit:contain}
.count{position:absolute;right:8px;bottom:8px;background:rgba(0,0,0,.65);padding:4px 10px;border-radius:6px;font-weight:700}
.after{display:flex;align-items:center;gap:10px;font-size:14px;color:#9AA3B2}
.after img{height:56px;aspect-ratio:16/9;object-fit:contain;border-radius:6px;background:#000}
.buttons{flex:1;display:flex;gap:10px;min-height:110px}
button{flex:1;border:none;border-radius:14px;font-size:22px;font-weight:700;color:#fff;background:#3F4553;white-space:nowrap}
button.go{flex:2;background:#7C5CFF}
button:active{filter:brightness(1.3)}
.msg{text-align:center;color:#9AA3B2;padding:30px 10px}
</style></head><body>
<header><select id="deck"></select><span id="tally" class="tally"></span></header>
<main id="main">
 <div class="now"><img id="now" alt=""><span class="count" id="count"></span></div>
 <div class="after"><img id="nextImg" alt=""><span id="nextText"></span></div>
</main>
<div class="buttons"><button id="prev">&#9664;</button><button id="nxt" class="go">Next &#9654;</button></div>
<script>
let decks=[],key=new URLSearchParams(location.search).get('input')||localStorage.getItem('obsmixDeck')||'',shown='';
const $=id=>document.getElementById(id);
function deck(){return decks.find(d=>d.key===key)||decks[0];}
function pic(d,n){return '/api/slides/picture?input='+encodeURIComponent(d.key)+'&n='+n+'&v='+encodeURIComponent(d.version);}
function draw(){
 const sel=$('deck');
 const names=decks.map(d=>d.key+d.name).join();
 if(sel.dataset.names!==names){sel.dataset.names=names;sel.innerHTML='';
  decks.forEach(d=>{const o=document.createElement('option');o.value=d.key;o.textContent=d.number+'  '+d.name;sel.appendChild(o);});}
 const d=deck();
 if(!d){$('main').innerHTML='<div class="msg">No PowerPoint input in obsMix.<br>Add one (Add Input &gt; PowerPoint).</div>';return;}
 sel.value=d.key;
 $('tally').textContent=d.onAir?'ON AIR':d.preview?'PREVIEW':'';
 $('tally').className='tally'+(d.onAir?' air':d.preview?' prv':'');
 if(d.converting||!d.count){$('count').textContent=d.converting?'Loading...':'No slides';return;}
 $('count').textContent=d.index+' / '+d.count;
 const id=d.key+'|'+d.index+'|'+d.version;
 if(id!==shown){shown=id;$('now').src=pic(d,d.index);
  if(d.index<d.count){$('nextImg').src=pic(d,d.index+1);$('nextImg').style.visibility='visible';$('nextText').textContent='Next: '+(d.index+1);}
  else{$('nextImg').style.visibility='hidden';$('nextText').textContent='Last slide';}}
}
async function poll(){try{const r=await fetch('/api/slides',{cache:'no-store'});decks=(await r.json()).decks||[];draw();}catch(e){$('count').textContent='obsMix not found';}}
async function go(fn){const d=deck();if(!d)return;
 await fetch('/api/?Function='+fn+'&Input='+encodeURIComponent(d.key)).catch(()=>{});poll();}
$('prev').onclick=()=>go('PreviousSlide');$('nxt').onclick=()=>go('NextSlide');
$('deck').onchange=e=>{key=e.target.value;localStorage.setItem('obsmixDeck',key);shown='';draw();};
document.addEventListener('keydown',e=>{if(['ArrowRight','PageDown',' '].includes(e.key))go('NextSlide');if(['ArrowLeft','PageUp'].includes(e.key))go('PreviousSlide');});
let sx=null;document.addEventListener('touchstart',e=>{sx=e.touches[0].clientX;});
document.addEventListener('touchend',e=>{if(sx===null)return;const dx=e.changedTouches[0].clientX-sx;sx=null;
 if(Math.abs(dx)>60)go(dx<0?'NextSlide':'PreviousSlide');});
poll();setInterval(poll,500);
</script></body></html>)HTML";

} // namespace

QByteArray SlidesWeb::page()
{
	return QByteArray(Html);
}

QByteArray SlidesWeb::stateJson(Engine *engine)
{
	QJsonArray decks;
	int number = 0;
	for (const auto &in : engine->inputs()) {
		number++;
		if (in->type != InputType::Slides || !in->photos)
			continue;
		const PhotosState *ps = in->photos.get();
		QJsonObject d;
		d["key"] = in->key;
		d["number"] = number;
		d["name"] = in->name;
		d["index"] = ps->files.isEmpty() ? 0 : ps->index + 1;
		d["count"] = int(ps->files.size());
		d["onAir"] = engine->program() == in.get();
		d["preview"] = engine->preview() == in.get();
		d["converting"] = ps->converting;
		d["version"] = ps->folder.section(QLatin1Char('/'), -1); // changes when the deck is drawn again
		decks.append(d);
	}
	QJsonObject root;
	root["decks"] = decks;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QString SlidesWeb::pictureFile(Engine *engine, const QString &key, int index)
{
	for (const auto &in : engine->inputs())
		if (in->key == key && in->photos && index >= 1 && index <= in->photos->files.size())
			return in->photos->files[index - 1];
	return {};
}

QByteArray SlidesWeb::phonePicture(const QString &file)
{
	QImage image(file);
	if (image.isNull())
		return {};
	if (image.width() > 960)
		image = image.scaledToWidth(960, Qt::SmoothTransformation);
	QByteArray jpeg;
	QBuffer buffer(&jpeg);
	buffer.open(QIODevice::WriteOnly);
	image.save(&buffer, "JPG", 80);
	return jpeg;
}

QString SlidesWeb::phoneLink(const QString &key)
{
	// The network a phone is on: an interface that is up, not a container / virtual bridge.
	QString address;
	for (const QNetworkInterface &nif : QNetworkInterface::allInterfaces()) {
		const QString name = nif.name();
		if (!(nif.flags() & QNetworkInterface::IsUp) || !(nif.flags() & QNetworkInterface::IsRunning) ||
		    (nif.flags() & QNetworkInterface::IsLoopBack) || name.startsWith(QLatin1String("docker")) ||
		    name.startsWith(QLatin1String("br-")) || name.startsWith(QLatin1String("veth")) ||
		    name.startsWith(QLatin1String("virbr")) || nif.humanReadableName().contains(QLatin1String("vEthernet")))
			continue;
		for (const QNetworkAddressEntry &entry : nif.addressEntries()) {
			const QHostAddress a = entry.ip();
			if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLinkLocal()) {
				address = a.toString();
				break;
			}
		}
		if (!address.isEmpty())
			break;
	}
	if (address.isEmpty())
		address = QStringLiteral("127.0.0.1");
	const int port = QSettings().value(QStringLiteral("api/httpPort"), 8088).toInt();
	QString link = QStringLiteral("http://%1:%2/slides").arg(address).arg(port);
	if (!key.isEmpty())
		link += QStringLiteral("?input=") + QString::fromLatin1(QUrl::toPercentEncoding(key));
	return link;
}
