import SwiftUI
import AppKit
import UniformTypeIdentifiers

let ocean = Color(red:0.015,green:0.46,blue:0.43)
let mintInk = Color(red:0.21,green:0.84,blue:0.74)
private let panelColor=Color(nsColor:.controlBackgroundColor)

struct Artwork: View {
    var body: some View {
        Canvas { ctx,_ in
            func block(_ x:CGFloat,_ y:CGFloat,_ w:CGFloat,_ h:CGFloat,_ color:Color,_ r:CGFloat=0) {
                ctx.fill(Path(roundedRect:CGRect(x:x,y:y,width:w,height:h),cornerRadius:r),with:.color(color))
            }
            let ink=Color(red:0.08,green:0.18,blue:0.23)
            let metal=Color(red:0.68,green:0.79,blue:0.78)
            let paper=Color(red:0.98,green:0.96,blue:0.86)
            for i in 0..<27 { for j in 0..<9 where (i+j)%2==1 {
                block(CGFloat(7+i*10),CGFloat(7+j*10),1.7,1.7,ocean.opacity(0.22),1)
            }}
            block(24,24,72,53,ink,5)
            block(28,28,64,45,Color(red:0.10,green:0.26,blue:0.30),2)
            block(18,76,84,6,metal,3)
            block(51,76,19,3,ink,1)
            block(213,60,17,16,metal,2)
            block(183,12,78,54,ink,6)
            block(186,15,72,48,paper,4)
            block(191,20,52,38,ink,5)
            block(195,24,44,30,Color(red:0.03,green:0.27,blue:0.25),3)
            block(248,23,7,7,metal,2)
            block(248,50,7,4,.orange,1)
            block(178,70,88,14,ink,3)
            block(181,73,82,8,metal,2)
            block(232,75,24,3,ink)
            block(171,84,63,6,ink,2)
            block(173,84,59,4,paper,1)
            for i in 0..<5 {
                block(43+CGFloat(i*3),39+CGFloat(i*3),4,4,mintInk)
                block(43+CGFloat(i*3),63-CGFloat(i*3),4,4,mintInk)
                block(202+CGFloat(i*2),30+CGFloat(i*2),3,3,mintInk)
                block(202+CGFloat(i*2),46-CGFloat(i*2),3,3,mintInk)
            }
            block(62,62,13,4,mintInk)
            block(216,46,12,3,mintInk)
            for i in 0..<9 {block(100+CGFloat(i*9),46,5,3,ocean.opacity(0.75),1)}
            for i in 0..<3 {
                block(171-CGFloat(i*3),46-CGFloat(i*3),4,3,ocean)
                block(171-CGFloat(i*3),46+CGFloat(i*3),4,3,ocean)
            }
            block(118,22,34,43,ink,4)
            block(121,25,28,37,paper,2)
            block(137,25,12,12,metal)
            block(126,42,17,3,ocean);block(126,49,12,3,ocean)
            for center in [(111,17),(160,68),(273,38),(12,50)] {
                block(CGFloat(center.0-4),CGFloat(center.1),10,2,.orange)
                block(CGFloat(center.0),CGFloat(center.1-4),2,10,.orange)
            }
        }.frame(width:286,height:98).accessibilityHidden(true)
    }
}

struct Panel<Content:View>:View {
    @ViewBuilder let content:()->Content
    var body:some View {
        VStack(spacing:16,content:content).padding(20).frame(maxWidth:.infinity,maxHeight:.infinity)
            .background(panelColor,in:RoundedRectangle(cornerRadius:17))
            .overlay(RoundedRectangle(cornerRadius:17).stroke(.primary.opacity(0.10)))
    }
}

extension Model {
    func drop(_ providers:[NSItemProvider]) {
            let group=DispatchGroup()
            var urls=[Int:URL]()
            for (i,provider) in providers.enumerated() {
                group.enter()
                provider.loadDataRepresentation(forTypeIdentifier:UTType.fileURL.identifier){ data,_ in
                    DispatchQueue.main.async{
                        if let d=data,let url=URL(dataRepresentation:d,relativeTo:nil),url.isFileURL {urls[i]=url}
                        group.leave()
                    }
                }
            }
            group.notify(queue:.main){self.add(urls.sorted{$0.key<$1.key}.map{$0.value})}
    }
}

struct MainView:View {
    @ObservedObject var m:Model
    @Environment(\.colorScheme) var scheme
    @State private var targeted=false
    @State private var copied=false
    var accent:Color {scheme == .dark ? mintInk:ocean}
    func button(_ title:String,_ symbol:String,action:@escaping ()->Void)->some View {
        Button(action:action){Image(systemName:symbol).font(.system(size:17,weight:.medium)).frame(width:28,height:28).contentShape(Rectangle())}
            .buttonStyle(.plain).help(title).accessibilityLabel(title)
    }
    var header:some View {
        HStack(spacing:13) {
            Image(nsImage:NSApp.applicationIconImage).resizable().frame(width:56,height:56)
            VStack(alignment:.leading,spacing:2) {
                Text("Союз-Неон").font(.system(size:23,weight:.bold))
                Text("Обмен файлами через АРГОН").foregroundStyle(.secondary)
            }
            Spacer()
            Button {m.refresh();m.sheet = .settings} label:{
                HStack(spacing:7) {
                    Image(systemName:"network")
                    Text(m.peer).monospacedDigit()
                    Image(systemName:"gearshape")
                }.padding(.horizontal,12).padding(.vertical,8)
                    .background(.primary.opacity(0.055),in:Capsule())
            }.buttonStyle(.plain).help("Адрес платы и папка приёма").disabled(m.busy)
            button("Как передать файл","questionmark.circle"){m.sheet = .help}
        }
    }
    var tabs:some View {
        HStack(spacing:4) {
            ForEach([false,true],id:\.self) { incoming in
                let selected=m.incoming==incoming
                Button { if !selected {m.reset(incoming)} } label: {
                    Label(incoming ? "Принять с Неона" : "Отправить на Неон",systemImage:incoming ? "arrow.down.to.line" : "arrow.up.from.line")
                        .font(.system(size:15,weight:.semibold))
                        .frame(maxWidth:.infinity,minHeight:38)
                        .background(selected ? ocean:Color.clear,in:RoundedRectangle(cornerRadius:9))
                        .foregroundStyle(selected ? Color.white : Color.secondary)
                        .contentShape(Rectangle())
                }.buttonStyle(.plain).disabled(!selected && m.busy)
            }
        }.padding(4).background(.primary.opacity(0.05),in:RoundedRectangle(cornerRadius:12))
    }
    var upload:some View {
        VStack(spacing:11){
            Artwork()
            Text("Перетащите файл сюда").font(.system(size:23,weight:.bold))
            Text("Mac подготовит имя, размер и команду для Неона.").foregroundStyle(.secondary).font(.system(size:14))
            Button("Выбрать файл…"){m.chooseFile()}.buttonStyle(.borderedProminent).tint(ocean)
                .controlSize(.large).keyboardShortcut(.defaultAction).padding(.top,8)
            Text("Можно выбрать несколько файлов").font(.callout).foregroundStyle(.secondary)
        }.frame(maxWidth:.infinity,maxHeight:.infinity)
            .background(accent.opacity(targeted ? 0.16:0.04),in:RoundedRectangle(cornerRadius:17))
            .overlay(RoundedRectangle(cornerRadius:17).stroke(accent.opacity(targeted ? 1:0.48),style:StrokeStyle(lineWidth:1.7,dash:[7,5])))
    }
    var receive:some View {
        Panel {
            VStack(alignment:.leading,spacing:14) {
                HStack {
                    Text("Файл на Неоне").font(.title2.bold())
                    Spacer()
                    Button {
                        m.sheet = .catalog
                        if m.catalogDate == nil { m.loadCatalog() }
                    } label:{Label("Каталог Неона…",systemImage:"folder.badge.gearshape")}.controlSize(.large)
                        .buttonStyle(.borderedProminent).tint(ocean)
                }
                if let last=m.recent.first {
                    HStack {
                        Text("Недавний").foregroundStyle(.secondary)
                        Button(last.path+"  ·  \(last.size) Б") {m.pick(last)}.buttonStyle(.link).lineLimit(1)
                    }
                }
                HStack(alignment:.top,spacing:16){
                    VStack(alignment:.leading,spacing:6) {
                        Text("Имя или путь").fontWeight(.medium)
                        TextField("DEMO.MOD",text:$m.name).controlSize(.large)
                    }
                    VStack(alignment:.leading,spacing:6){
                        Text("Размер в байтах").fontWeight(.medium)
                        TextField("39148",text:$m.size).controlSize(.large)
                    }.frame(width:165)
                }
                Text("Выберите файл в каталоге, чтобы заполнить оба поля. Если вводите только имя, Неон ищет файл в /NET/SHARE.").foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
                if !m.name.isEmpty && !m.size.isEmpty,let why=m.validation {Text(why).foregroundColor(.orange)}
                Divider()
                HStack {
                    Button {m.sheet = .settings} label:{
                        Label(m.folder.lastPathComponent,systemImage:"folder")
                    }.help(m.folder.path).buttonStyle(.link).lineLimit(1)
                    Spacer()
                    Button("Подготовить приём"){m.begin()}.disabled(m.validation != nil)
                        .buttonStyle(.borderedProminent).controlSize(.large).keyboardShortcut(.defaultAction)
                }
            }.padding(.horizontal,8)
        }
    }
    var status:some View {
        Panel {
            HStack(spacing:12) {
                Image(systemName:m.incoming ? "arrow.down.doc.fill":"arrow.up.doc.fill").font(.system(size:28)).foregroundStyle(accent)
                VStack(alignment:.leading,spacing:4){
                    Text(m.source?.lastPathComponent ?? m.path).font(.title3.bold()).lineLimit(1).truncationMode(.middle)
                    HStack {
                        Text("\(m.bytes) байт").monospacedDigit()
                        if !m.incoming {
                            Text("→  /NET/SHARE/"+m.path)
                            if m.stage == .waiting {button("Изменить имя на Неоне","pencil.circle"){m.rename()}}
                        }
                    }.foregroundStyle(.secondary)
                }
                Spacer()
                if m.stage == .waiting {
                    TimelineView(.periodic(from:.now,by:1)){ context in
                        let sec=max(0,Int(m.deadline.timeIntervalSince(context.date)))
                        Label(String(format:"%d:%02d",sec/60,sec%60),systemImage:"timer").monospacedDigit().foregroundStyle(.secondary)
                    }
                }
            }
            if m.stage == .preparing {
                ProgressView("Подготовка файла…")
            } else if m.stage == .waiting {
                VStack(alignment:.leading,spacing:11) {
                    Text("На Неоне введите «Запусти Аргон», затем команду ниже").font(.headline).foregroundStyle(mintInk)
                    Text(m.command).font(.system(size:19,weight:.medium,design:.monospaced)).textSelection(.enabled)
                        .lineLimit(3).fixedSize(horizontal:false,vertical:true).foregroundColor(.white)
                    HStack {
                        Text("Затем нажмите ВК").foregroundStyle(.white.opacity(0.7))
                        Spacer()
                        Button {m.copy(m.command);copied=true} label:{
                            Label(copied ? "Скопировано":"Копировать",systemImage:copied ? "checkmark":"doc.on.doc")
                        }.buttonStyle(.plain).foregroundColor(.white)
                    }
                }.padding(18).frame(maxWidth:.infinity,alignment:.leading)
                    .background(Color(red:0.05,green:0.16,blue:0.20),in:RoundedRectangle(cornerRadius:12))
                Text("Если АРГОН уже открыт, введите только команду. Для остановки музыки — «Стоп».").font(.callout).foregroundStyle(.secondary)
            } else {
                Text(m.progress == m.bytes ? "Ожидаем завершения обмена…" : (m.incoming ? "Принимаем файл…" : "Отправляем файл…")).font(.title3.weight(.medium))
                ProgressView(value:Double(m.progress),total:Double(max(m.bytes,1))).tint(accent)
                Text("\(m.progress) из \(m.bytes) байт").monospacedDigit()
            }
            HStack{
                Text(m.queue.isEmpty ? "АРГОН  ·  "+m.peer : "Ещё в очереди  \(m.queue.count)").foregroundStyle(.secondary)
                Spacer()
                Button(m.queue.isEmpty ? "Отменить":"Отменить всё"){m.stop()}.keyboardShortcut(.cancelAction)
            }
        }
    }
    func success(_ f:Item)->some View {
        Panel {
            Image(systemName:"checkmark.circle.fill").font(.system(size:43)).foregroundStyle(accent)
            Text(m.incoming ? "Файл сохранён" : "Файл отправлен").font(.title.bold())
            Text(f.destination ?? "/NET/SHARE/"+f.name).font(.system(.body,design:.monospaced)).textSelection(.enabled).lineLimit(2).truncationMode(.middle)
            if !m.incoming {Text("Проверьте сообщение «Файл принят» на Неоне.").foregroundStyle(.secondary)}
            else if let match=m.hashMatches {
                Label(match ? "SHA-256 совпадает с отправленным файлом" : "Содержимое отличается от отправленного файла",
                      systemImage:match ? "checkmark.shield":"exclamationmark.triangle")
                    .foregroundColor(match ? accent:.orange)
            }
            HStack {
                Text("\(f.size) байт").monospacedDigit()
                Button("Скопировать SHA-256"){m.copy(f.sha ?? "");copied=true}.buttonStyle(.link)
                if copied {Image(systemName:"checkmark")}
            }
            HStack {
                if let path=f.destination {Button("Показать в Finder"){m.reveal(path)}}
                else if m.queue.isEmpty {Button("Принять обратно"){m.pick(f);m.begin()}}
                Button(m.queue.isEmpty ? "Ещё один файл":"Далее · \(m.queue.count)") {
                    if m.queue.isEmpty {m.reset(m.incoming)} else {m.next()}
                }.buttonStyle(.borderedProminent)
            }.controlSize(.large)
        }
    }
    var failed:some View {
        Panel {
            Image(systemName:"exclamationmark.triangle").font(.largeTitle).foregroundStyle(.orange)
            Text("Обмен не завершён").font(.title2.bold())
            Text(m.error).multilineTextAlignment(.center).frame(maxWidth:470).textSelection(.enabled)
            HStack {
                Button("Назад"){m.stop()}
                if !m.queue.isEmpty {Button("Пропустить"){m.next()}}
                Button("Настройки"){m.refresh();m.sheet = .settings}
                Button("Повторить"){m.begin()}.buttonStyle(.borderedProminent)
            }.controlSize(.large)
        }
    }
    var footer:some View {
        HStack {
            VStack(alignment:.leading,spacing:4){
                Text(m.busy ? "Mac   "+m.activeIP : (m.local.isEmpty ? "Проверьте настройки сети":"Mac   "+m.local))
                    .font(.system(.body,design:.monospaced)).fontWeight(.medium)
                Text("Приём в "+m.folder.path.replacingOccurrences(of:NSHomeDirectory(),with:"~"))
                    .font(.callout).foregroundStyle(.secondary).lineLimit(1).truncationMode(.middle)
            }
            Spacer()
            if !m.history.isEmpty {
                Button {m.sheet = .recent} label:{Label("Недавние",systemImage:"clock")}.disabled(m.busy || !m.queue.isEmpty)
            }
            button("Открыть папку приёма","folder"){do {
                try FileManager.default.createDirectory(at:m.folder,withIntermediateDirectories:true)
                NSWorkspace.shared.open(m.folder)
            } catch {NSAlert(error:error).runModal()}}
        }
    }
    var body:some View {
        VStack(spacing:19){
            header
            tabs
            Group {
                switch m.stage {
                case .idle:if m.incoming {receive} else {upload}
                case .done:if let item=m.result {success(item)}
                case .failed:failed
                default:status
                }
            }.frame(maxWidth:.infinity,maxHeight:.infinity)
            footer
        }.padding(26).frame(minWidth:680,minHeight:570)
        .background(Color(nsColor:.windowBackgroundColor))
        .tint(ocean)
        .onChange(of:m.stage){_ in copied=false}
        .onDrop(of:[UTType.fileURL],isTargeted:$targeted){ providers in
            m.drop(providers)
            return true
        }.sheet(item:$m.sheet) { sheet in
            switch sheet {
            case .settings:SettingsView(m:m)
            case .catalog:CatalogView(m:m)
            case .recent:CatalogView(m:m,recent:true)
            case .help:HelpView()
            }
        }
        .alert("Имя файла на Неоне",isPresented:$m.editingName){
            TextField("DEMO.MOD",text:$m.pendingName)
            Button("Отмена"){if m.confirmSuffix { m.stop() } else {m.stage = .idle;m.begin()}}
            Button("Применить"){
                m.confirmSuffix=false;m.name=m.pendingName.uppercased();m.stage = .idle;m.begin()
            }.disabled(!Neon.valid(m.pendingName.uppercased()) || m.used.contains(m.pendingName.uppercased()))
        } message:{Text(m.confirmSuffix ? "Расширение изменится. Содержимое файла останется прежним. Подтвердите имя в /NET/SHARE или отмените отправку." : "До 8 букв или цифр в имени и до 3 в расширении. Занятые имена исключены.")}
    }
}
