import SwiftUI
import AppKit

@main
final class Delegate:NSObject,NSApplicationDelegate,NSWindowDelegate {
    static func main() {
        let app=NSApplication.shared
        let delegate=Delegate()
        app.delegate=delegate
        app.setActivationPolicy(.regular)
        withExtendedLifetime(delegate){app.run()}
    }

    let model=Model()
    var window:NSWindow!
    var startup=[URL]()

    @objc func openFile(){model.chooseFile()}
    @objc func about(){model.sheet = .help}
    @objc func setup(){
        guard !model.busy else {NSSound.beep();return}
        model.refresh()
        model.sheet = .settings
    }
    func applicationDidBecomeActive(_ notification: Notification) { if !model.busy { model.refresh() } }
    func application(_ sender: NSApplication,openFiles names:[String]){
        let files=names.map{URL(fileURLWithPath:$0)}
        if let w=window {w.makeKeyAndOrderFront(nil);model.add(files)}
        else {startup+=files}
        sender.reply(toOpenOrPrint:.success)
    }
    func applicationDidFinishLaunching(_ notification:Notification) {
        let menu=NSMenu()
        func submenu(_ title:String)->NSMenu{
            let sub=NSMenu(title:title)
            let item=NSMenuItem()
            item.title=title;menu.addItem(item);item.submenu=sub
            return sub
        }
        let app=submenu("АРГОН")
        app.addItem(withTitle:"Как передать файл",action:#selector(about),keyEquivalent:"?").target=self
        app.addItem(withTitle:"Настройки…",action:#selector(setup),keyEquivalent:",").target=self
        app.addItem(.separator())
        app.addItem(withTitle:"Скрыть АРГОН",action:#selector(NSApplication.hide(_:)),keyEquivalent:"h")
        app.addItem(withTitle:"Завершить АРГОН",action:#selector(NSApplication.terminate(_:)),keyEquivalent:"q")
        let file=submenu("Файл")
        file.addItem(withTitle:"Выбрать файлы…",action:#selector(openFile),keyEquivalent:"o").target=self
        file.addItem(withTitle:"Закрыть окно",action:#selector(NSWindow.performClose(_:)),keyEquivalent:"w")
        let edit=submenu("Правка")
        for (name,action,key) in [("Отменить","undo:","z"),("Вырезать","cut:","x"),("Копировать","copy:","c"),("Вставить","paste:","v"),("Выделить всё","selectAll:","a")] {
            edit.addItem(withTitle:name,action:Selector(action),keyEquivalent:key)
        }
        let windows=submenu("Окно")
        windows.addItem(withTitle:"Свернуть",action:#selector(NSWindow.performMiniaturize(_:)),keyEquivalent:"m")
        NSApp.windowsMenu=windows;NSApp.mainMenu=menu
        window=NSWindow(contentRect:NSRect(x:0,y:0,width:730,height:604),styleMask:[.titled,.closable,.miniaturizable,.resizable],backing:.buffered,defer:false)
        window.title="АРГОН"
        window.delegate=self
        window.isReleasedWhenClosed=false
        window.contentView=NSHostingView(rootView: MainView(m:model))
        window.setContentSize(NSSize(width:730,height:604))
        window.contentMinSize=NSSize(width:680,height:570)
        window.center()
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps:true)
        if !startup.isEmpty { model.add(startup);startup=[] }
        #if SNAPSHOT
        Smoke.start(self)
        #endif
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender:NSApplication)->Bool {true}
    func windowShouldClose(_ sender:NSWindow)->Bool {mayExit()}
    func applicationShouldTerminate(_ sender:NSApplication)->NSApplication.TerminateReply {mayExit() ? .terminateNow:.terminateCancel}
    func mayExit()->Bool {
        if model.busy {
            let alert=NSAlert()
            alert.messageText="Остановить обмен и выйти?"
            alert.informativeText="Незавершённая передача будет отменена."
            alert.addButton(withTitle:"Продолжить обмен")
            alert.addButton(withTitle:"Выйти")
            guard alert.runModal() == .alertSecondButtonReturn else { return false }
            model.stop()
        }
        return true
    }
}
