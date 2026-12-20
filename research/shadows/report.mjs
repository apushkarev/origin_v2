import {readFileSync, writeFileSync} from 'node:fs';
import {fileURLToPath} from 'node:url';
const [, , measurements, destination, summary]=process.argv;
if(!measurements||!destination)throw Error('node report.mjs results.json new-report.html [metrics.json]');
const load=name=>readFileSync(fileURLToPath(new URL(name,import.meta.url)),'utf8');
const payload=readFileSync(measurements,'utf8');
const data=JSON.parse(payload);
if(!data.photos.length)throw Error('Provide a profiled Bayer photo when running the study.');
const page=load('template.html').replace('<div id="additional"></div>',()=>load('notes.html'))+
 '<script type="application/json" id="measurements">'+payload.replaceAll('<','\\u003c')+'</script>\n<script>\n'+load('view.js')+'\n</script></body></html>\n';
writeFileSync(destination,page,{flag:'wx'});
if(summary) {
 for(const p of data.photos)for(const stat of Object.values(p.results)){delete stat.jpg;delete stat.matched;}
 writeFileSync(summary,JSON.stringify(data,null,2)+'\n',{flag:'wx'});
}
