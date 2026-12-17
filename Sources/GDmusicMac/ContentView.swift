import SwiftUI
import AppKit
import GDmusicCore

struct ContentView: View {
    @EnvironmentObject private var model: AppModel

    private var sourceSelection: Binding<Int> {
        Binding(
            get: { model.sourceIndex },
            set: { model.selectSource($0) }
        )
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack(spacing: 8) {
                Text("关键词：")
                TextField("输入歌曲名或歌手", text: $model.keyword)
                    .textFieldStyle(.roundedBorder)
                    .disabled(model.isBusy)
                    .onSubmit { model.startSearch() }
                Button("搜索") { model.startSearch() }
                    .disabled(model.isBusy)
            }

            HStack(spacing: 8) {
                Text("歌单：")
                TextField("粘贴网易云歌单链接或歌单 ID", text: $model.playlistInput)
                    .textFieldStyle(.roundedBorder)
                    .disabled(model.isBusy)
                    .onSubmit { model.startPlaylistImport() }
                Button("导入歌单") { model.startPlaylistImport() }
                    .disabled(model.isBusy)
            }

            HStack(spacing: 8) {
                Text("音源：")
                Picker("", selection: sourceSelection) {
                    ForEach(GDmusicCatalog.sources.indices, id: \.self) { index in
                        Text(sourceMenuItem(at: index)).tag(index)
                    }
                }
                .labelsHidden()
                .pickerStyle(.menu)
                .frame(width: 260)
                .disabled(model.isBusy)

                Text(model.sourceStatusText)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .truncationMode(.tail)
                Spacer(minLength: 0)
            }

            Table(model.songs, selection: $model.selectedSongIDs) {
                TableColumn("序号") { song in
                    Text(model.rowNumber(for: song))
                        .monospacedDigit()
                }
                .width(min: 48, ideal: 58)

                TableColumn("歌曲名", value: \.name)
                    .width(min: 160, ideal: 320)

                TableColumn("歌手", value: \.artist)
                    .width(min: 120, ideal: 200)

                TableColumn("专辑", value: \.album)
                    .width(min: 160, ideal: 320)
            }
            .frame(minHeight: 260, idealHeight: 380)
            .disabled(model.isBusy)

            HStack(spacing: 8) {
                Text("音质：")
                Picker("", selection: $model.qualityIndex) {
                    ForEach(GDmusicCatalog.qualities.indices, id: \.self) { index in
                        Text(GDmusicCatalog.qualities[index].label).tag(index)
                    }
                }
                .labelsHidden()
                .pickerStyle(.menu)
                .frame(width: 190)
                .disabled(model.isBusy)

                Button("下载选中歌曲") { model.downloadSelected() }
                    .disabled(!model.canDownloadSelected)
                Button("下载全部") { model.downloadAll() }
                    .disabled(!model.canDownloadAll)
                Button("重试失败歌曲") { model.retryFailedDownloads() }
                    .disabled(!model.canRetryFailed)
                Spacer(minLength: 0)
                Button("打开音乐文件夹") { model.openMusicFolder() }
            }

            progressView
                .frame(height: 10)

            Text(model.statusText)
                .font(.callout)
                .lineLimit(1)
                .truncationMode(.tail)
                .frame(maxWidth: .infinity, alignment: .leading)

            logView
                .frame(minHeight: 115, idealHeight: 165)
        }
        .padding(14)
        .frame(minWidth: 940, minHeight: 620)
        .alert("GDmusic", isPresented: $model.showAlert) {
            Button("好", role: .cancel) {}
        } message: {
            Text(model.alertMessage)
        }
        .onDisappear {
            model.cancelCurrentTask()
        }
    }

    private func sourceMenuItem(at index: Int) -> String {
        let source = GDmusicCatalog.sources[index]
        return source.label + (source.initiallyAvailable ? " (可用)" : " (暂未开放)")
    }

    @ViewBuilder
    private var progressView: some View {
        switch model.progress {
        case .idle:
            ProgressView(value: 0.0, total: 1.0)
                .progressViewStyle(.linear)
                .opacity(0.35)
        case .indeterminate:
            ProgressView()
                .progressViewStyle(.linear)
        case .determinate(let value):
            ProgressView(value: min(max(value, 0.0), 1.0), total: 1.0)
                .progressViewStyle(.linear)
        }
    }

    private var logView: some View {
        ScrollViewReader { proxy in
            ScrollView {
                VStack(alignment: .leading, spacing: 0) {
                    Text(model.logText.isEmpty ? " " : model.logText)
                        .font(.system(size: 11, design: .monospaced))
                        .textSelection(.enabled)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .padding(8)
                    Color.clear
                        .frame(height: 1)
                        .id("LOG_BOTTOM")
                }
            }
            .background(Color(nsColor: .textBackgroundColor))
            .clipShape(RoundedRectangle(cornerRadius: 6))
            .overlay(
                RoundedRectangle(cornerRadius: 6)
                    .stroke(Color.secondary.opacity(0.25), lineWidth: 1)
            )
            .onChange(of: model.logText) { _ in
                proxy.scrollTo("LOG_BOTTOM", anchor: .bottom)
            }
        }
    }
}
