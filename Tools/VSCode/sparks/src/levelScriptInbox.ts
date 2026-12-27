// 창 사이로 레벨 스크립트 요청을 넘기는 폴더다(Docs/Design/SparksLevelScriptCommands.ko.md 4절). 주소는 마지막으로 쓴 창이 받으므로, 그
// 창에 프로젝트가 없으면 요청을 여기에 두고 프로젝트의 창을 연다. 그 창의 확장이 요청을 가져간다. 확장의 전역 저장 폴더는 프로필이 달라도
// 하나다. `vscode`를 쓰지 않아 node로 시험한다.

import { randomUUID } from "crypto";
import { FSWatcher, watch } from "fs";
import * as fs from "fs/promises";
import * as path from "path";
import { isSamePath } from "./levelScriptTarget";
import { renameWithRetries } from "./serverSlots";

// 새 창에서 작업 공간을 신뢰하기 전에는 확장이 시작하지 않는다. 그 창에 답할 시간을 둔다.
export const RequestLifetimeMilliseconds = 10 * 60 * 1000;

// ms로 센 시각의 자릿수다.
const TimeDigits = 15;

const PostedExtension = ".json";
const WritingExtension = ".tmp";
const ClaimedExtension = ".claimed";

// path와 query는 받은 주소의 것이다(query는 percent-encoding을 푼 글자).
export interface LevelScriptRequest {
    readonly folder: string;
    readonly path: string;
    readonly query: string;
}

interface PostedRequest extends LevelScriptRequest {
    readonly posted: number;
}

export interface LevelScriptInboxOptions {
    readonly directory: string;
    // 이 창이 연 폴더다. 폴더 하나만 연 창이 아니면 undefined다.
    readonly folder: () => string | undefined;
    readonly receive: (request: LevelScriptRequest) => void;
    readonly log: (message: string) => void;
    readonly now?: () => number;
}

export class LevelScriptInbox {
    private watcher: FSWatcher | undefined;
    private expiry: NodeJS.Timeout | undefined;
    // 훑기는 하나씩 한다.
    private work: Promise<void> = Promise.resolve();
    private disposed = false;

    constructor(private readonly options: LevelScriptInboxOptions) {}

    // 감시를 먼저 걸고 이미 있는 요청을 읽는다. 순서가 반대면 그 사이에 온 요청을 놓친다.
    async start(): Promise<void> {
        await fs.mkdir(this.options.directory, { recursive: true });
        if (this.disposed) {
            return;
        }

        this.watcher = watch(this.options.directory, () => void this.scan());
        this.watcher.on("error", (error) => this.options.log(`Sparks: requests from other windows stop: ${error.message}`));
        await this.scan();
    }

    // 요청을 남기고, 그것을 거두는 함수를 돌려준다(창을 열지 못했을 때 쓴다). 다른 창이 덜 쓴 파일을 읽지 않게 다 쓴 뒤 이름을 바꾼다.
    async post(request: LevelScriptRequest): Promise<() => Promise<void>> {
        const posted: PostedRequest = { folder: request.folder, path: request.path, query: request.query, posted: this.now() };
        // 이름의 차례가 남긴 차례다.
        const file = path.join(this.options.directory, `${String(posted.posted).padStart(TimeDigits, "0")}-${randomUUID()}`);
        await fs.mkdir(this.options.directory, { recursive: true });
        await fs.writeFile(file + WritingExtension, JSON.stringify(posted), { encoding: "utf8", flag: "wx" });
        await renameWithRetries(file + WritingExtension, file + PostedExtension);
        // 아무도 가져가지 않으면 이 창이 지우고 까닭을 남긴다.
        clearTimeout(this.expiry);
        this.expiry = setTimeout(() => void this.scan(), RequestLifetimeMilliseconds + 1000);
        this.expiry.unref();
        return () => fs.rm(file + PostedExtension, { force: true });
    }

    // 이 창의 요청을 가져오고 오래된 것을 지운다.
    scan(): Promise<void> {
        this.work = this.work.then(() => this.scanOnce()).catch((error: unknown) => this.logFailure(error));
        return this.work;
    }

    dispose(): void {
        this.disposed = true;
        this.watcher?.close();
        clearTimeout(this.expiry);
    }

    private async scanOnce(): Promise<void> {
        for (const name of this.disposed ? [] : (await fs.readdir(this.options.directory)).sort()) {
            const file = path.join(this.options.directory, name);
            try {
                if (name.endsWith(PostedExtension)) {
                    await this.take(file);
                } else if ((name.endsWith(WritingExtension) || name.endsWith(ClaimedExtension)) && (await this.isAbandoned(file))) {
                    await fs.rm(file, { force: true });
                }
            } catch (error) {
                this.logFailure(error); // 한 파일의 실패가 다음 요청을 막지 않게 한다
            }
        }
    }

    private logFailure(error: unknown): void {
        this.options.log(`Sparks: a request from another window could not be read: ${(error as Error).message}`);
    }

    private async take(file: string): Promise<void> {
        const text = await fs.readFile(file, "utf8").catch(ignoreMissing);
        if (text === undefined) {
            return; // 다른 창이 가져갔다
        }

        const request = parseRequest(text);
        const folder = this.options.folder();
        const reason = request === undefined ? "it is damaged" : this.isExpired(request.posted) ? `no window of '${request.folder}' took it` : undefined;
        if (reason === undefined && (folder === undefined || !isSamePath(folder, request!.folder))) {
            return;
        }

        // 이름을 바꾼 창 하나만 갖는다.
        const claimed = file.slice(0, -PostedExtension.length) + ClaimedExtension;
        const renamed = await renameWithRetries(file, claimed).then(() => true).catch(ignoreMissing);
        if (renamed === undefined) {
            return;
        }

        if (reason !== undefined) {
            this.options.log(`Sparks: a level script request was dropped because ${reason}.`);
        } else if (!this.disposed) {
            this.options.receive({ folder: request!.folder, path: request!.path, query: request!.query });
        }

        await fs.rm(claimed, { force: true });
    }

    // 쓰거나 가져가다 끝난 창이 남긴 파일인지다.
    private async isAbandoned(file: string): Promise<boolean> {
        const found = await fs.stat(file).catch(ignoreMissing);
        return found !== undefined && this.isExpired(found.mtimeMs);
    }

    // 시계를 되돌리면 앞선 시각이 남는다. 그것도 오래된 것으로 본다.
    private isExpired(time: number): boolean {
        return Math.abs(this.now() - time) > RequestLifetimeMilliseconds;
    }

    private now(): number {
        return this.options.now?.() ?? Date.now();
    }
}

function ignoreMissing(error: NodeJS.ErrnoException): undefined {
    if (error.code !== "ENOENT") {
        throw error;
    }

    return undefined;
}

function parseRequest(text: string): PostedRequest | undefined {
    try {
        const value = JSON.parse(text) as Partial<PostedRequest> | null;
        const valid = typeof value?.folder === "string" && typeof value.path === "string" && typeof value.query === "string" && typeof value.posted === "number";
        return valid ? (value as PostedRequest) : undefined;
    } catch {
        return undefined;
    }
}
