# libatomicwrite

macOS のビルドには、Darwin のファイル操作だけを提供する `libcocoa::darwin_files` が必要です。単体で構成するときは、インストール済みの libcocoa を `CMAKE_PREFIX_PATH` から指定します。

単一ファイルをアトミックに公開する C ライブラリです。macOS、Windows、Linux に対応しています。保存先と同じディレクトリに一時ファイルを作り、データを分割して書き込みます。確定すると完成済みのファイルが最終名で読めるようになります。

## ビルドとインストール

実装は C17、公開ヘッダーは C99 と C++ で利用できます。ビルドには CMake 3.21 以上と対象 OS の C17 ツールチェーンが必要です。

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/build/install"
```

利用側の CMake プロジェクトからは、インストール先を `CMAKE_PREFIX_PATH` に指定します。

```cmake
find_package(atomicwrite CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE atomicwrite::atomicwrite)
```

既定で静的ライブラリをビルドします。`-DBUILD_SHARED_LIBS=ON` で共有ライブラリ、`-DATOMICWRITE_BUILD_EXAMPLES=OFF` でサンプルを省いた構成を選べます。

Windows の PowerShell では次のコマンドを実行します。複数構成のジェネレーターでサンプルを実行する場合、実行ファイルは `build/Release` にあります。共有構成をインストールした場合、実行時に DLL をインストール先の `bin` から見つけられるようにします。

```powershell
cmake -S . -B build
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix "$PWD/build/install"
```

## 保存 API

`<atomicwrite/atomicwrite.h>` をインクルードします。各関数は `atomicwrite_result` を返します。結果の `status` で状態を判定でき、`os_error` には macOS と Linux では `errno`、Windows では Win32 エラー番号が入ります。

| 関数 | 動作 |
| --- | --- |
| `atomicwrite_begin` | 保存先とモードを受け取り、一時ファイルを作ります。成功時に呼び出し側がハンドルを所有します。 |
| `atomicwrite_append` | バイト列を追記します。短い書き込みを処理し、macOS と Linux では `EINTR` を再試行します。 |
| `atomicwrite_rewrite_prefix` | 書き込み済みの範囲内で先頭を更新します。ファイル長と次の追記位置を保ちます。 |
| `atomicwrite_preserve_permissions` | 確定前に呼ぶと、保存先にある通常ファイルの権限ビットを一時ファイルへ写します（macOS と Linux）。所有者、ACL、拡張属性は写しません。Windows では何もしません。 |
| `atomicwrite_commit` | 一時ファイルを同期して閉じ、最終名で公開します。Linux では公開後に親ディレクトリも同期します。 |
| `atomicwrite_cancel` | 未公開の一時ファイルを片付けます。ハンドルは以後も解放が必要です。 |
| `atomicwrite_free` | 残りの後処理を行い、ハンドルを解放します。後処理の結果を返します。 |

WAV の場合は、仮のヘッダーを追記し、PCM をブロックごとに追記します。サイズが確定したら `atomicwrite_rewrite_prefix` でヘッダーを更新し、確定します。

`ATOMICWRITE_REPLACE` は既存の項目を置き換えられるモードです。`ATOMICWRITE_CREATE_NEW` は排他的に公開し、同名の項目があれば `ATOMICWRITE_CONFLICT` を返します。OS またはボリュームが排他的な名前変更に対応していない場合は `ATOMICWRITE_EXCLUSIVE_UNSUPPORTED` を返します。

確定前に最終名を開くと、元のファイルが読めるか、保存先がまだ存在しない状態です。書き込み・同期・一時ファイルのクローズ・公開の失敗は個別のステータスで返り、元の保存先は保持されます。書き込みに失敗した場合、または確定を試みた後は、取消しと解放だけが可能です。再試行は新しい `atomicwrite_begin` から始めます。

確定の `ATOMICWRITE_OK` と `ATOMICWRITE_PUBLISHED_CLEANUP_FAILED` は、どちらも公開済みです。後者は macOS と Linux で、公開後に親ディレクトリの記述子を閉じられなかった場合に返ります。Linux では公開後のディレクトリ同期の失敗もこの結果になります。取消しや解放で公開済みのファイルが消えることはありません。未公開の一時ファイルの除去に失敗した場合は、同じハンドルで取消しを再試行できます。解放は後処理の成否にかかわらずハンドルを破棄します。

同じハンドルの操作は呼び出し側で直列化し、ライブラリの一時ファイルはライブラリに管理を任せます。macOS と Linux では開始時に開いた親ディレクトリを使うため、開始呼び出し中は親パスを安定させてください。Windows では開始時に解決した絶対パスを使うため、ハンドルを解放するまで親パスを安定させてください。

## ファイルシステム上の扱い

最終名で完成済みの内容を読めることと、電源断後に名前や内容が残ることは別の性質です。保存結果の耐久性は、以下の同期処理とファイルシステムやストレージの保証に依存します。

| OS | 同期と公開 |
| --- | --- |
| macOS | 一時ファイルを `fsync` してから `renameat`、または `renameatx_np(RENAME_EXCL)` で公開します。親ディレクトリの同期と `F_FULLFSYNC` は行いません。 |
| Linux | 一時ファイルを `fsync` してから `renameat`、または `renameat2(RENAME_NOREPLACE)` で公開します。公開後に親ディレクトリの `fsync` を実行するため、親ディレクトリを読み取り用に開ける必要があります。 |
| Windows | `FlushFileBuffers` の後、一時ファイルを閉じて同じディレクトリ内で `MoveFileExW` を実行します。上書きモードだけに `MOVEFILE_REPLACE_EXISTING` を渡します。別ボリュームへのコピーは許可せず、親ディレクトリの同期は行いません。 |

Windows の保存先引数は UTF-8 です。ほかのプロセスが削除共有を許可せずに保存先を開いている場合、上書き確定は `ATOMICWRITE_PUBLISH_FAILED` になり、元の内容が残ります。ハンドルを閉じた後、新しい保存処理で再試行できます。削除共有を指定した場合も、上書きの成否は Windows とファイルシステムの名前変更ルールに従います。 [Microsoft の名前変更 API](https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-movefileexw) [Microsoft のファイル共有フラグ](https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-createfilew)

- **強制終了**。公開前に強制終了した場合、同じディレクトリに一時ファイルが残ることがあります。macOS と Linux では `.atomicwrite-*`、Windows では `AW` と16進数字6桁、拡張子に16進数字3桁を使います。
- **権限と属性**。公開されるのは新規作成した一時ファイルです。元のファイルの属性は引き継ぎません（権限ビットは `atomicwrite_preserve_permissions` で引き継げます）。macOS と Linux の初期モードは `0600` を基準に `umask` が適用されます。Windows は親ディレクトリからの既定の継承規則でアクセス制御を設定します。
- **シンボリックリンク**。macOS と Linux では、保存先の最終成分がシンボリックリンクなら、上書きモードではリンクの項目そのものが置き換わります。新規作成モードではリンク切れも同名競合です。

## サンプルと試験

```sh
sample_dir=$(mktemp -d)
./build/atomicwrite_example "$sample_dir/output.txt"
cat "$sample_dir/output.txt"
./build/atomicwrite_example "$sample_dir/cancelled.txt" --cancel
test ! -e "$sample_dir/cancelled.txt"
```

サンプルは分割追記と先頭の書き直しを行います。既存の出力を置き換える場合は `--replace`、公開せず終了する場合は `--cancel` を指定します。

CTest は作成・上書き・競合・空ファイル・追記・先頭更新・取消しを実ファイルで照合します。macOS と Linux ではシステムコール差し替えで短い書き込み、割り込み、書き込み・同期・公開の失敗を再現し、別プロセスから上書き中のファイルを読み取ります。Linux では公開後の親ディレクトリ同期の失敗も再現します。Windows では日本語と補助平面文字を含むパスを試し、別プロセスが開いた保存先の上書き失敗と解放後の再試行を照合します。いずれの OS でも、二つのプロセスが同じパスに新規作成を試みたとき、一方だけが成功することを検証します。

インストール試験では別の CMake プロジェクトから C99 と C++ の利用側をビルドして実行します。クロスビルドの場合は対象 OS で実行できるよう、利用側も同じツールチェーンで構成して試験します。

| 実行環境 | 確認した範囲 |
| --- | --- |
| macOS 15.8.3 arm64、APFS | 静的・共有構成の CTest とインストール試験。 |
| Ubuntu 24.04.5 LTS arm64、Linux 6.8、ext4 | 静的・共有構成の CTest とインストール試験。新規作成・上書きの両方で、名前変更の後に親ディレクトリの `fsync` が成功することを `strace` で確認。 |
| Windows 11 PE arm64、ビルド 26100.9457、NTFS | 静的・共有構成の Windows 用試験と、別ディレクトリからインストール済みパッケージにリンクした C99・C++ 実行ファイル。ビルドには LLVM-MinGW を使用。 |

ネットワークボリューム、上記以外のファイルシステム、実際の電源断は未検証です。Windows x64 はビルドと Wine 上での実行を確認しました。Windows x64 のネイティブ実行と MSVC ビルドは未検証です。
