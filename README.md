# ElfMn1Toggle

<img src="icon.svg" width="128" alt="ElfMn1Toggle icon">

Sony 空間再現ディスプレイ **ELF-MN1（SR Display MN）** を、Windows 側で
ワンクリック切断／再接続（拡張モード）するための軽量ツールです。

Windows でディスプレイを切断すると ELF-MN1 は待機状態に入り、
バックライトが消灯します。本体背面の電源ボタンに触らずに
その状態へ入れたり、拡張モードで戻したりできます。

- 単体 exe 約 52 KB、インストール不要、管理者権限不要
- 依存は Windows 標準 DLL のみ

## 使い方

`ElfMn1Toggle.exe` をダブルクリックするとタスクトレイに常駐します。

- トレイアイコンを **ダブルクリック**：切断 ⇄ 再接続
- **右クリック**：メニュー（切断／再接続（拡張）／状態／ディスプレイ一覧／終了）
- 常駐中に exe をもう一度ダブルクリックしてもトグルします

切断前の配置（位置・解像度など）を保存し、再接続時はまずその構成へ
戻そうとします。戻せない場合は Windows の拡張トポロジで再接続します。

## コマンドライン

```
ElfMn1Toggle.exe /toggle    切断 ⇄ 再接続
ElfMn1Toggle.exe /off       切断（待機状態へ）
ElfMn1Toggle.exe /on        再接続（拡張モード）
ElfMn1Toggle.exe /status    状態を表示
ElfMn1Toggle.exe /list      Windows が認識しているディスプレイ一覧
```

ショートカットやホットキーランチャーから `/toggle` を呼ぶ使い方もできます。

表示名が `SR Display MN` / `ELF-MN1` と異なる環境では
`/name:表示名の一部` で対象を指定できます。まず `/list` で確認してください。

## 注意

- ELF-MN1 が唯一の有効なディスプレイの場合は、安全のため切断しません。
- これは Windows 側の表示切断です。DC IN 側の AC アダプター給電は
  切れません（待機時消費電力は仕様上 0.5 W 以下）。
- ログと切断前の構成は `%LOCALAPPDATA%\ElfMn1Toggle\` に保存されます。
  うまくいかない場合は `log.txt` と `/list` の出力を確認してください。
- 未署名 exe のため、初回起動時に SmartScreen の警告が出る場合があります。

## ビルド

MinGW-w64 の場合:

```
x86_64-w64-mingw32-gcc -O2 -s -mwindows -municode -o ElfMn1Toggle.exe ^
    ElfMn1Toggle.c -luser32 -lshell32 -lcomctl32
```

`build.bat` は Visual Studio の `cl.exe` 用です。
