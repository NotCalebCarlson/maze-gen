import os
import shutil
import subprocess
import pygame



class Renderer:
    def __init__(
        self,
        maze,
        wall_width=1,
        hall_width=1,
        offset=0,
        fullscreen=True,
        video_path=None,
        fps=60,
        color_halls_by_length=False,
        length_color_scale=1.5,
    ):
        self.width = len(maze)
        self.height = len(maze[0])

        self.wall_width = wall_width
        self.hall_width = hall_width
        self.offset = offset
        self.color_halls_by_length = color_halls_by_length
        self.length_color_scale = length_color_scale

        self.wall_color = pygame.Color(100, 100, 100)
        self.trace_color = pygame.Color(0, 0, 0)
        self.hall_color = pygame.Color(0, 0, 0)

        self.screen_size = (
            int((self.width - 1) / 2 * (self.hall_width + self.wall_width) + self.wall_width + self.offset * 2),
            int((self.height - 1) / 2 * (self.hall_width + self.wall_width) + self.wall_width + self.offset * 2),
        )
        self.fullscreen = fullscreen
        self.screen = None
        self._video_proc = None
        self._video_path = None

        pygame.init()

        self.canvas = pygame.Surface(self.screen_size)
        self.canvas.fill(pygame.Color(0, 0, 0))
        self._draw_rect_region(maze, 0, 0, self.width - 1, self.height - 1)

        self._apply_display_mode()
        self.clock = pygame.time.Clock()

        self.running = True
        self.dirty_regions = []

        if video_path:
            self.start_recording(video_path, fps=fps)

    def start_recording(self, video_path, fps=60):
        """Stream rendered frames from self.canvas into a .webm video via ffmpeg."""
        if self._video_proc is not None:
            self.stop_recording()

        ffmpeg_bin = shutil.which("ffmpeg")
        if ffmpeg_bin is None:
            raise RuntimeError("ffmpeg was not found on PATH; cannot record video.")

        parent = os.path.dirname(video_path)
        if parent:
            os.makedirs(parent, exist_ok=True)

        w, h = self.screen_size
        self._video_proc = subprocess.Popen(
            [
                ffmpeg_bin,
                "-y",
                "-loglevel", "error",
                "-f", "rawvideo",
                "-pix_fmt", "rgb24",
                "-s", f"{w}x{h}",
                "-r", str(fps),
                "-i", "-",
                "-vf", "pad=ceil(iw/2)*2:ceil(ih/2)*2",
                "-c:v", "libvpx-vp9",
                "-deadline", "good",
                "-cpu-used", "4",
                "-row-mt", "1",
                "-crf", "24",
                "-b:v", "0",
                "-pix_fmt", "yuv420p",
                video_path,
            ],
            stdin=subprocess.PIPE,
        )
        self._video_path = video_path
        self._record_frame()

    def _record_frame(self):
        if self._video_proc is not None and self._video_proc.stdin is not None:
            try:
                self._video_proc.stdin.write(pygame.image.tobytes(self.canvas, "RGB"))
            except BrokenPipeError:
                self.stop_recording()

    def stop_recording(self):
        """Finalize and close any active ffmpeg video recording."""
        proc = self._video_proc
        if proc is None:
            return
        self._video_proc = None
        if proc.stdin is not None:
            try:
                proc.stdin.close()
            except OSError:
                pass
        proc.wait()
        if proc.returncode not in (0, None):
            raise RuntimeError(f"ffmpeg exited with code {proc.returncode} while writing {self._video_path}")

    def save_image(self, path):
        """Save the current pixel-perfect canvas to an image file."""
        parent = os.path.dirname(path)
        if parent:
            os.makedirs(parent, exist_ok=True)
        pygame.image.save(self.canvas, path)

    def _apply_display_mode(self):
        if self.screen is not None or pygame.display.get_surface() is not None:
            pygame.display.quit()
            pygame.display.init()

        if self.fullscreen:
            self.screen = pygame.display.set_mode((0, 0), pygame.FULLSCREEN)
        else:
            self.screen = pygame.display.set_mode(self.screen_size, 0)

        pygame.event.clear([pygame.KEYDOWN, pygame.KEYUP])
        self._present()

    def _present(self, dirty_rects=None):
        if self.screen is None:
            return
        if dirty_rects:
            screen_rect = self.screen.get_rect()
            clipped_rects = []
            for rect in dirty_rects:
                clipped = rect.clip(screen_rect)
                if clipped.width > 0 and clipped.height > 0:
                    self.screen.blit(self.canvas, clipped, clipped)
                    clipped_rects.append(clipped)
            if clipped_rects:
                pygame.display.update(clipped_rects)
        else:
            self.screen.fill(pygame.Color(0, 0, 0))
            self.screen.blit(self.canvas, (0, 0))
            pygame.display.flip()

    def toggle_fullscreen(self):
        """Toggle between fullscreen and windowed display modes."""
        self.fullscreen = not self.fullscreen
        self._apply_display_mode()

    def _cell_pixel_pos(self, index):
        return self.offset + ((index + 1) // 2) * self.wall_width + (index // 2) * self.hall_width

    def _cell_size(self, index):
        return self.wall_width if index % 2 == 0 else self.hall_width

    def _draw_cell_at(self, cell, x_px, y_px, rect_width, rect_height):
        if rect_width <= 0 or rect_height <= 0:
            return
        rect = pygame.Rect(x_px, y_px, rect_width, rect_height)
        if cell.type == "Wall" or cell.type is None:
            self.canvas.fill(self.wall_color, rect)
        elif cell.type == "Trace":
            self.canvas.fill(self.trace_color, rect)
        elif cell.type == "Hall":
            if self.color_halls_by_length:
                length = cell.path_length or 0
                grey = int(min(max(length * self.length_color_scale, 0), 255))
                self.canvas.fill(pygame.Color(grey, grey, grey), rect)
            else:
                self.canvas.fill(self.hall_color, rect)

    def _draw_rect_region(self, maze, x1, y1, x2, y2):
        x1 = max(0, x1)
        y1 = max(0, y1)
        x2 = min(self.width - 1, x2)
        y2 = min(self.height - 1, y2)
        if x1 > x2 or y1 > y2:
            return None

        start_x_px = self._cell_pixel_pos(x1)
        start_y_px = self._cell_pixel_pos(y1)

        y_px = start_y_px
        for y in range(y1, y2 + 1):
            rect_height = self._cell_size(y)
            x_px = start_x_px
            for x in range(x1, x2 + 1):
                rect_width = self._cell_size(x)
                self._draw_cell_at(maze[x][y], x_px, y_px, rect_width, rect_height)
                x_px += rect_width
            y_px += rect_height

        return pygame.Rect(start_x_px, start_y_px, x_px - start_x_px, y_px - start_y_px)

    def _is_window(self, obj):
        if not isinstance(obj, (list, tuple)) or not obj:
            return False
        first = obj[0]
        return isinstance(first, (list, tuple)) and bool(first) and hasattr(first[0], "coord")

    def _window_bounds(self, window):
        xs = [cell.coord[0] for col in window for cell in col]
        ys = [cell.coord[1] for col in window for cell in col]
        return (min(xs), min(ys), max(xs), max(ys))

    def _iter_regions(self, regions):
        if hasattr(regions, "coord"):
            yield regions.coord
            return
        if self._is_window(regions):
            yield self._window_bounds(regions)
            return
        if isinstance(regions, tuple) and len(regions) in (2, 4) and all(isinstance(v, int) and not isinstance(v, bool) for v in regions):
            yield regions
            return
        for region in regions:
            if hasattr(region, "coord"):
                yield region.coord
            elif self._is_window(region):
                yield self._window_bounds(region)
            else:
                yield region

    def mark_cell(self, x, y):
        """Queue a single (x, y) cell coordinate for the next draw_dirty call."""
        self.dirty_regions.append((x, y))

    def mark_region(self, x1, y1, x2, y2):
        """Queue an inclusive (x1, y1, x2, y2) cell region for the next draw_dirty call."""
        self.dirty_regions.append((x1, y1, x2, y2))

    def mark_window(self, window):
        """Queue the inclusive cell region covered by a 2D window of MazeCells."""
        self.dirty_regions.append(self._window_bounds(window))

    def draw_dirty(self, maze):
        """Redraw only the queued dirty cell regions and clear the queue."""
        result = self.draw(maze, self.dirty_regions)
        self.dirty_regions.clear()
        return result

    def draw(self, maze, regions=None):
        """Render the maze to the screen.

        Args:
            maze: 2D list of MazeCell objects indexed as maze[x][y].
            regions: Optional cell region(s) to update instead of the full maze.
                May be None (full maze), a single (x, y) cell, a single
                (x1, y1, x2, y2) inclusive cell bounding box, a MazeCell, a 2D
                window of MazeCells, or an iterable of those.
        """
        if regions is None:
            self._draw_rect_region(maze, 0, 0, self.width - 1, self.height - 1)
            self._present()
            self._record_frame()
        else:
            dirty_rects = []
            for region in self._iter_regions(regions):
                if len(region) == 2:
                    x, y = region
                    rect = self._draw_rect_region(maze, x, y, x, y)
                elif len(region) == 4:
                    x1, y1, x2, y2 = region
                    rect = self._draw_rect_region(maze, x1, y1, x2, y2)
                else:
                    raise ValueError(f"Invalid cell region {region!r}; expected (x, y) or (x1, y1, x2, y2).")
                if rect is not None:
                    dirty_rects.append(rect)

            if dirty_rects:
                self._present(dirty_rects)
                self._record_frame()

        should_toggle = False
        for event in pygame.event.get():
            if event.type == pygame.QUIT:
                self.running = False
                self.stop_recording()
                return False
            if event.type == pygame.KEYDOWN and event.key == pygame.K_F11 and not getattr(event, "repeat", False):
                should_toggle = True

        if should_toggle:
            self.toggle_fullscreen()

        self.clock.tick(1000)
        return True


def render_maze(maze, base_path):
    """ Given a maze_state, it will render the maze and save an image with the image settings of the maze.
    Args:
        maze: The state of the maze to be rendered.
        base_bath: The base file path to the location the file should be saved. (This should have no trailing slash)
    """

    width = len(maze)
    height = len(maze[0])

    wall_width = 6
    hall_width = 4

    offset = 0
    pygame.init()
    screen = pygame.display.set_mode(((width-1) / 2 * (hall_width + wall_width) + wall_width + offset * 2, (height-1) / 2 * (hall_width + wall_width) + wall_width + offset * 2))
    clock = pygame.time.Clock()
    running = True

    screen.fill(pygame.Color(255, 255, 255))
    pygame.display.flip()

    rect_width = wall_width
    rect_height = wall_width

    x_ = offset
    y_ = offset

    for y in range(len(maze[0])):
        if y % 2 == 0:
            rect_height = wall_width
        else:
            rect_height = hall_width
        for x in range(len(maze)):
            if x % 2 == 0:
                rect_width = wall_width
            else:
                rect_width = hall_width

            if maze[x][y].type == "Wall":
                screen.fill(pygame.Color(20, 25, 25), pygame.Rect(x_, y_, rect_width, rect_height))
            if maze[x][y].type == "Trace":
                screen.fill(pygame.Color(0, 0, 0), pygame.Rect(x_, y_, rect_width, rect_height))
            if maze[x][y].type == "Hall":
                # if not maze[x][y].path_length:
                #     maze[x][y].path_length = 0
                grey = (min(maze[x][y].path_length, 1000) // 1000) * 255
                screen.fill(pygame.Color(0, 0, 0), pygame.Rect(x_, y_, rect_width, rect_height))

            x_ += rect_width
        x_ = offset
        y_ += rect_height
    
    pygame.display.flip()
    pygame.image.save(screen, f"{base_path}/maze MPI:{MINIMUM_PATH_LENGTH} PROB:{PROBABILITIES}.png")

    while running == True:

        for event in pygame.event.get():
            if event.type == pygame.QUIT:
                running = False
    
        clock.tick(60)

    pygame.quit()
       