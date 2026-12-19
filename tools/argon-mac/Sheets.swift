import SwiftUI
import AppKit

struct SettingsView:View {
    @ObservedObject var m:Model
    @Environment(\.dismiss) var dismiss
    @State private var peer:String
    @State private var selected:String
    @State private var dir:URL
    init(m:Model) {
        self.m=m
        _peer=State(initialValue:m.peer)
        _selected=State(initialValue:m.preferred)
        _dir=State(initialValue:m.folder)
    }
    var body:some View {
        VStack(alignment:.leading,spacing:18) {
            Text("Настройки обмена").font(.title2.bold())
            VStack(alignment:.leading,spacing:7) {
                Text("IPv4 платы АРГОН").font(.headline)
                TextField("IPv4-адрес платы",text:$peer).controlSize(.large)
                Text("Подключиться сможет только этот адрес. Используйте доверенную локальную сеть. Передача не шифруется.").foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
            }
            VStack(alignment:.leading,spacing:6) {
                Text("Адрес Mac").font(.headline)
                HStack {
                    Picker("",selection:$selected) {
                        Text("Автоматически").tag("")
                        ForEach(m.networks,id:\.self) { ip in
                            Text(ip.ip+"  ·  "+ip.device).tag(ip.ip)
                        }
                    }.labelsHidden()
                    Button("Обновить"){m.refresh()}
                }
                let ip=m.networks.first(where:{$0.matches(peer)})?.ip
                if selected.isEmpty {Text(ip ?? "Не найдена общая подсеть. Проверьте адрес платы.").foregroundStyle(.secondary)}
            }
            VStack(alignment:.leading,spacing:6) {
                Text("Папка для принятых файлов").font(.headline)
                HStack {
                    Text(dir.path).lineLimit(2).truncationMode(.middle)
                    Spacer()
                    Button("Изменить…"){
                        let dialog=NSOpenPanel()
                        dialog.canChooseDirectories=true;dialog.canChooseFiles=false;dialog.canCreateDirectories=true
                        dialog.prompt="Выбрать"
                        if dialog.runModal() == .OK,let url=dialog.url { dir=url }
                    }
                }
                Text("Если имя занято, к нему добавится номер.").foregroundStyle(.secondary)
            }
            Divider()
            HStack {
                Spacer()
                Button("Отмена"){dismiss()}.keyboardShortcut(.cancelAction)
                Button("Сохранить"){m.saveNetwork(peer,selected,dir);dismiss()}
                    .keyboardShortcut(.defaultAction)
                    .disabled(!LocalIP.lan(peer) || (!selected.isEmpty && !m.networks.contains(where:{$0.ip==selected})))
            }
        }.padding(26).frame(width:510)
    }
}

struct HelpView:View {
    @Environment(\.dismiss) var dismiss
    var body:some View {
        VStack(alignment:.leading,spacing:16) {
            Text("Как передать файл").font(.title2.bold())
            Text("Подключите оба устройства к одной локальной сети. Проверьте IP платы в настройках приложения. На Неоне введите «Запусти Аргон». Если играет музыка, остановите её командой «Стоп».")
            Text("С Mac на Неон").font(.headline)
            Text("Перетащите файл в окно. На Неоне введите показанную команду и нажмите ВК. Если имя занято, нажмите карандаш рядом с именем и задайте другое. После приёма закройте АРГОН и введите «Открой /NET/SHARE».")
            Text("С Неона на Mac").font(.headline)
            Text("Откройте «Каталог Неона» и введите показанную команду в окне АРГОН на Неоне. Для этого нужна ОС с командой «Каталог». Выберите файл и нажмите «Подготовить приём». Введите вторую команду на Неоне. После изменений на CF обновите каталог. Для старой ОС используйте ручной ввод или вкладку «Из образа».")
            Text("Порт открывается на пять минут для одного подключения. Отдельная команда «Соедини» не требуется. При отказе проверьте разрешения macOS для локальной сети и входящих соединений приложения АРГОН.")
                .foregroundStyle(.secondary)
            HStack{Spacer();Button("Понятно"){dismiss()}.keyboardShortcut(.defaultAction)}
        }.lineSpacing(3).padding(26).frame(width:530).fixedSize(horizontal:false,vertical:true)
    }
}

struct CatalogView: View {
    enum Source { case live, recent, image }
    @ObservedObject var m: Model
    @Environment(\.dismiss) var dismiss
    @State private var query = ""
    @State private var source: Source
    private var folder:String {
        get {m.catalogFolder}
        nonmutating set {m.catalogFolder=newValue}
    }
    @State private var copied = false

    init(m:Model, recent:Bool = false) {
        self.m=m
        _source=State(initialValue:recent ? .recent : .live)
    }
    private var rows:[Item] {
        let requested = query.trimmingCharacters(in:.whitespacesAndNewlines)
        let all:[Item]
        switch source {
        case .live: all=m.live
        case .recent: all=m.recent
        case .image: all=m.catalog
        }
        if !requested.isEmpty {
            return all.filter { $0.path.localizedCaseInsensitiveContains(requested) }
        }
        guard source == .live else {return all}
        let prefix=folder+"/"
        return all.filter { file in
            file.path.hasPrefix(prefix) && !file.path.dropFirst(prefix.count).contains("/")
        }.sorted {
            if $0.directory != $1.directory {return $0.directory == true}
            return $0.name.localizedStandardCompare($1.name) == .orderedAscending
        }
    }
    private func goUp() {
        folder=String(folder.dropLast((folder as NSString).lastPathComponent.count+1))
    }
    @ViewBuilder private var operation:some View {
        if m.catalogState.active {
            VStack(alignment:.leading,spacing:12) {
                HStack {
                    if case .waiting = m.catalogState {
                        Text("Введите команду в окне АРГОН на Неоне").font(.headline)
                    } else {
                        Text("Получение каталога").font(.headline)
                    }
                    Spacer()
                    Button("Отменить"){m.cancelCatalog()}
                }
                switch m.catalogState {
                case .waiting(let command, let until):
                    HStack {
                        Text(command).font(.system(size:19,weight:.medium,design:.monospaced))
                            .textSelection(.enabled)
                        Spacer()
                        Button {m.copy(command);copied=true} label:{
                            Image(systemName:copied ? "checkmark":"doc.on.doc")
                        }.buttonStyle(.plain).help("Скопировать команду")
                    }.foregroundStyle(.white).padding(15)
                        .background(Color(red:0.05,green:0.16,blue:0.20),in:RoundedRectangle(cornerRadius:10))
                    HStack {
                        Text("Ожидание платы "+m.peer)
                        Spacer()
                        Text(until,style:.timer).monospacedDigit().fixedSize()
                    }.foregroundStyle(.secondary)
                case .receiving(let n):
                    HStack {ProgressView().controlSize(.small);Text("Получено записей  "+String(n))}
                default: ProgressView().controlSize(.small)
                }
                Text("Нужна ОС с командой «Каталог». Остановите музыку командой «Стоп». Передаются только имена, пути и размеры с IDE/CF.")
                    .foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
            }.padding(16).background(ocean.opacity(0.07),in:RoundedRectangle(cornerRadius:12))
        } else {
            HStack {
                VStack(alignment:.leading,spacing:4) {
                    if let date=m.catalogDate {
                        Text("IDE/CF   ·   "+m.peer).font(.headline)
                        let files=m.live.filter{$0.directory != true}.count
                        Text(date.formatted(date:.numeric,time:.standard)+"   ·   Файлов "+String(files)+"   ·   Папок "+String(m.live.count-files)).foregroundStyle(.secondary)
                    } else {
                        Text("Системный диск IDE/CF").font(.headline)
                        Text("Запросите список файлов и папок с платы "+m.peer).foregroundStyle(.secondary)
                    }
                }
                Spacer()
                Button {copied=false; m.loadCatalog()} label:{
                    Label(m.catalogDate == nil ? "Получить каталог" : "Обновить",systemImage:"arrow.clockwise")
                }.buttonStyle(.borderedProminent).tint(ocean).controlSize(.large)
            }
            if case .failed(let message)=m.catalogState {
                Text(message + (m.catalogDate == nil ? "" : " Показан предыдущий список."))
                    .foregroundColor(.orange).fixedSize(horizontal:false,vertical:true)
            } else if m.catalogStale {
                Text("После передачи файла обновите список с Неона.").foregroundColor(.orange)
            }
        }
    }

    private func row(_ file:Item) -> some View {
        let directory=file.directory == true
        let compact=source == .live && query.isEmpty
        return HStack(spacing:12) {
            Image(systemName:directory ? "folder.fill" : (file.path.contains("/MUSIC/") ? "music.note" : "doc"))
                .foregroundColor(directory ? ocean : .secondary).frame(width:20)
            VStack(alignment:.leading,spacing:2) {
                Text(compact ? file.name : file.path).fontWeight(.medium)
                    .lineLimit(1).truncationMode(.middle).help(file.path)
                if let date=file.date {
                    Text(date.formatted(date:.abbreviated,time:.shortened)).font(.caption).foregroundStyle(.secondary)
                }
            }
            Spacer()
            if let dest=file.destination {
                Button{m.reveal(dest)}label:{Image(systemName:"folder")}.buttonStyle(.plain).help("Показать в Finder")
            }
            if !directory {
                Text(String(file.size)+" Б").monospacedDigit().foregroundStyle(.secondary)
            }
            Button(directory ? "Открыть" : "Выбрать") {
                if directory { folder=file.path;query="" }
                else { m.pick(file);dismiss() }
            }.frame(width:86)
        }.padding(.vertical,8).padding(.horizontal,5)
    }

    @ViewBuilder private var browser:some View {
        let visible=rows
        TextField("Поиск во всём списке по имени или пути",text:$query).controlSize(.large)
        if source == .live && query.isEmpty {
            HStack {
                Button {goUp()} label:{Image(systemName:"chevron.left")}.disabled(folder.isEmpty).help("На уровень выше")
                Button("IDE/CF") {folder=""}.buttonStyle(.link)
                Text(folder.isEmpty ? "/" : folder).lineLimit(1).truncationMode(.middle)
                Spacer()
                Text("Размер").font(.caption).foregroundStyle(.secondary).padding(.trailing,106)
            }
        }
        ScrollView {
            LazyVStack(spacing:0) {
                if visible.isEmpty {
                    Text(query.isEmpty ? "Список пуст" : "Совпадений нет").padding(.top,24).foregroundStyle(.secondary)
                }
                ForEach(visible) { file in row(file); Divider() }
            }
        }.id(folder + query)
        HStack {
            Text("Показано  "+String(visible.count)).foregroundStyle(.secondary)
            Spacer()
            if source == .recent && !m.history.isEmpty {
                Button("Очистить список"){m.clearHistory()}.help("Сохранённые файлы останутся на Mac")
            }
        }
    }
    var body:some View {
        VStack(alignment:.leading,spacing:12) {
            HStack {
                Text("Принять с Неона").font(.title2.bold())
                Spacer()
                Button("Закрыть"){m.cancelCatalog();dismiss()}.keyboardShortcut(.cancelAction)
            }
            Picker("",selection:$source) {
                Text("С Неона").tag(Source.live)
                Text("Недавние").tag(Source.recent)
                Text("Из образа").tag(Source.image)
            }.pickerStyle(.segmented).labelsHidden()
            switch source {
            case .live: operation
            case .recent: Text("Проверьте размер, если файл менялся после передачи.").foregroundStyle(.secondary)
            case .image: Text("Справочный список из образа ОС 0.6. Содержимое вашей CF может отличаться.").foregroundStyle(.secondary)
            }
            if source != .live || (m.catalogDate != nil && !m.catalogState.active) {browser}
            else {Spacer()}
        }.padding(22).frame(width:620,height:505)
            .background(Color(nsColor:.windowBackgroundColor))
            .tint(ocean)
            .onChange(of:source) { _ in m.cancelCatalog(); query="";copied=false }
            .onDisappear {m.cancelCatalog()}
    }
}
