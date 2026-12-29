// Rocks Strata가 여는 `vscode://rocks.sparks/levelScript/<명령>?<JSON>`이다(Docs/Design/SparksLevelScriptCommands.ko.md 4절): 언어
// 서버에 편집을 물어 레벨 스크립트에 적용한다. 다른 프로그램이나 웹 페이지도 이 주소를 열 수 있으므로, 신뢰한 작업 공간의 `.spark`
// 파일만 고친다(넣을 글자의 검사는 서버가 한다). 이 창에 없는 파일이면 그 프로젝트의 창으로 넘긴다.

import * as path from "path";
import * as vscode from "vscode";
import { Position, TextEdit } from "vscode-languageclient/node";
import { LevelScriptInbox } from "./levelScriptInbox";
import { isSparksSource, LevelScriptTarget, readTarget, SourceExtension } from "./levelScriptTarget";
import { ServerController } from "./serverController";

// 주소의 경로와 서버 요청 이름이다.
const Requests: ReadonlyMap<string, string> = new Map([
    ["/levelScript/addReference", "sparks/levelScript/addReference"],
    ["/levelScript/addEvent", "sparks/levelScript/addEvent"],
]);

// 확장의 전역 저장 폴더 안에서 요청을 넘기는 폴더다.
const InboxDirectoryName = "levelScriptRequests";

// 서버의 답이다. cursor는 편집한 원문의 위치다.
interface LevelScriptEdit {
    readonly version: number;
    readonly edits: TextEdit[];
    readonly cursor: Position;
}

// 주소에서 쓰는 부분이다. 다른 창이 넘긴 요청도 같은 모양이다.
interface LevelScriptLink {
    readonly path: string;
    readonly query: string;
}

export class LevelScriptUriHandler implements vscode.UriHandler, vscode.Disposable {
    // 요청은 하나씩 끝까지 처리한다(앞 편집이 적용된 원문에 다음 편집을 만든다).
    private queue: Promise<void> = Promise.resolve();

    private readonly inbox: LevelScriptInbox;

    constructor(private readonly controller: ServerController, private readonly output: vscode.LogOutputChannel, storage: string) {
        this.inbox = new LevelScriptInbox({
            directory: path.join(storage, InboxDirectoryName),
            folder: openFolderPath,
            receive: (request) => void this.enqueue(request, false),
            log: (message) => output.appendLine(message),
        });
    }

    // 다른 창이 넘긴 요청을 받기 시작한다.
    async start(): Promise<void> {
        try {
            await this.inbox.start();
        } catch (error) {
            this.output.appendLine(`Sparks: requests from other windows are not received: ${(error as Error).message}`);
        }
    }

    handleUri(uri: vscode.Uri): Promise<void> {
        return this.enqueue(uri, true);
    }

    dispose(): void {
        this.inbox.dispose();
    }

    // 넘겨받은 요청은 다시 넘기지 않는다(창 사이를 돌지 않게).
    private enqueue(link: LevelScriptLink, canHandOff: boolean): Promise<void> {
        this.queue = this.queue.then(() => this.run(link, canHandOff)).catch((error: unknown) => {
            const message = (error as Error).message;
            this.output.appendLine(`Sparks: '${link.path}' failed: ${message}`);
            void vscode.window.showErrorMessage(plainText(`The level script was not changed. ${message}`));
        });
        return this.queue;
    }

    private async run(link: LevelScriptLink, canHandOff: boolean): Promise<void> {
        const request = Requests.get(link.path);
        if (request === undefined) {
            throw new Error("The link does not name a Sparks command.");
        }

        const { folder, ...parameters } = parseParameters(link.query);
        if (canHandOff && folder !== undefined && !isInWorkspace(parameters.uri)) {
            await this.handOff(link, readTarget(parameters.uri, folder));
            return;
        }

        const document = await vscode.workspace.openTextDocument(levelScriptUri(parameters.uri));
        const editor = await vscode.window.showTextDocument(document);
        const edit = await this.controller.request<LevelScriptEdit>(request, { ...parameters, uri: document.uri.toString() });
        if (document.version !== edit.version) {
            throw new Error("The file changed while the edit was made. Try again.");
        }

        // 저장하지 않은 변경이 있던 파일은 저장하지 않는다(사용자가 끝내지 않은 내용을 컴파일하지 않게).
        const wasDirty = document.isDirty;
        if (edit.edits.length > 0) {
            const changes = new vscode.WorkspaceEdit();
            changes.set(document.uri, edit.edits.map((entry) => vscode.TextEdit.insert(toPosition(entry.range.start), entry.newText)));
            if (!(await vscode.workspace.applyEdit(changes))) {
                throw new Error("VS Code did not apply the edit.");
            }
        }

        const cursor = toPosition(edit.cursor);
        editor.selection = new vscode.Selection(cursor, cursor);
        editor.revealRange(new vscode.Range(cursor, cursor), vscode.TextEditorRevealType.InCenterIfOutsideViewport);
        if (wasDirty) {
            void vscode.window.showInformationMessage("The level script had unsaved changes, so it was not saved. Save it to use the change in Rocks Strata.");
        } else if (edit.edits.length > 0 && !(await document.save())) {
            void vscode.window.showErrorMessage("The level script was changed, but the file could not be saved. Save it to use the change in Rocks Strata.");
        }
    }

    // 요청을 남기고 프로젝트의 창을 연다. 이미 열려 있으면 VS Code가 그 창을 앞으로 가져온다.
    private async handOff(link: LevelScriptLink, target: LevelScriptTarget): Promise<void> {
        if (target.servers.length > 0 && !(await confirmServers(target.servers))) {
            this.output.appendLine(`Sparks: '${link.path}' was canceled.`);
            return;
        }

        if (!(await isSparksSource(target))) {
            throw new Error(`'${target.file}' is not a script of a Sparks package in '${target.folder}'.`);
        }

        const withdraw = await this.inbox.post({ folder: target.folder, path: link.path, query: link.query });
        try {
            // 아무것도 열지 않은 창은 그 자리에서 폴더를 연다. 그 밖의 창은 그대로 둔다.
            const isEmpty = vscode.workspace.workspaceFolders === undefined && vscode.window.tabGroups.all.every((group) => group.tabs.length === 0);
            await vscode.commands.executeCommand("vscode.openFolder", vscode.Uri.file(target.folder), isEmpty ? { forceReuseWindow: true } : { forceNewWindow: true });
        } catch (error) {
            await withdraw();
            throw error;
        }
    }
}

// 이 창이 폴더 하나만 열었으면 그 폴더다. `.code-workspace`나 여러 폴더를 연 창은 다른 창이 여는 폴더와 짝이 맞지 않는다.
function openFolderPath(): string | undefined {
    const folders = vscode.workspace.workspaceFolders;
    const isFolder = folders?.length === 1 && vscode.workspace.workspaceFile === undefined && folders[0].uri.scheme === "file";
    return isFolder ? folders[0].uri.fsPath : undefined;
}

function isInWorkspace(value: unknown): boolean {
    return typeof value === "string" && vscode.workspace.getWorkspaceFolder(vscode.Uri.file(path.resolve(vscode.Uri.parse(value, true).fsPath))) !== undefined;
}

async function confirmServers(servers: readonly string[]): Promise<boolean> {
    const open = "Open";
    const names = servers.map((server) => `'${server}'`).join(" and ");
    const detail = "A link asks to change a level script there. Your sign-in information can be sent to that server, so continue only if you know it.";
    return (await vscode.window.showWarningMessage(`Open a project on the network server ${names}?`, { modal: true, detail }, open)) === open;
}

// 알림은 `[글자](command:…)`를 누를 수 있는 링크로 그린다. 바깥에서 온 글자가 링크가 되지 않게 끊는다.
function plainText(message: string): string {
    return message.replace(/\]\(/g, "] (");
}

// query는 percent-encoding한 JSON 객체 하나다(vscode.Uri가 풀어서 준다).
function parseParameters(query: string): Record<string, unknown> {
    let value: unknown;
    try {
        value = JSON.parse(query);
    } catch {
        throw new Error("The request is not JSON.");
    }

    if (typeof value !== "object" || value === null || Array.isArray(value)) {
        throw new Error("The request is not a JSON object.");
    }

    return value as Record<string, unknown>;
}

// 신뢰한 작업 공간 안의 `.spark` 파일인지 보고 그 URI를 돌려준다.
function levelScriptUri(value: unknown): vscode.Uri {
    if (typeof value !== "string") {
        throw new Error("The request has no 'uri'.");
    }

    const uri = vscode.Uri.parse(value, true);
    // `getWorkspaceFolder`는 경로의 앞부분만 견주므로 `..`를 먼저 푼다.
    const file = vscode.Uri.file(path.resolve(uri.fsPath));
    if (uri.scheme !== "file" || !file.path.endsWith(SourceExtension)) {
        throw new Error("The request does not name a '.spark' file.");
    }

    if (!vscode.workspace.isTrusted) {
        throw new Error("This workspace is not trusted.");
    }

    if (vscode.workspace.getWorkspaceFolder(file) === undefined) {
        throw new Error(`'${file.fsPath}' is not in the folder that this window has open.`);
    }

    return file;
}

function toPosition(position: Position): vscode.Position {
    return new vscode.Position(position.line, position.character);
}
