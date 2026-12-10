from flags import flag, process_flags, program_flags
import random
import render
import pygame

MINIMUM_PATH_LENGTH = 20
ALLOW_ORPHANS = False

PROBABILITIES = [
    ("Forward", 10),
    ("Left", 1),
    ("Right", 1),
    ("Tee Right", 1),
    ("Tee Left", 1),
    ("Tee", 1),
    ("Cross", 1),
    ("Dead", 0.1)
]

# Do not touch this, this object will be populated later
EXAMPLE_MAZE = None

class MazeCell:
    """ A class representing a single cell in the maze.
    """
    def __init__(self, coord):
        self.path_length = None
        self.type = None
        self.coord = coord
        self.wall_ref = None

    def __str__(self):
        match self.type:
            case "Wall":
                return "#"
            case "Hall":
                return " "
            case "Start":
                return "S"
            case "End":
                return "E"
            case "Trace":
                return "."
            case None:
                return "`"
            case _:
                return "?"


class MazeWall:
    """ A simple class representing a continuous wall in the maze.
    """
    reference_IDs = [0,]

    def __init__(self, coordinates = None, is_master = False):
        MazeWall.reference_IDs.append(MazeWall.reference_IDs[-1] + 1)
        self.id = MazeWall.reference_IDs[-1]
        self.is_master = is_master
        if not coordinates:
            self.sibling_cells = []
            return
        self.sibling_cells = [coordinates,]

    def __eq__(self, other):
        if isinstance(other, MazeWall):
            return self.id == other.id
        else:
            return self.id == other

    def merge(self, other, maze_state):
        """ Merges this wall with another wall while updating the references of the old wall.
        Args:
            other: The old wall.
            maze_state: The state of the maze.
        """
        if len(other.sibling_cells) > len(self.sibling_cells):
            other.merge(self, maze_state)
            return

        if self == other:
            raise Exception("Wall was merged into self.")
        if other.is_master and self.is_master:
            raise Exception("LR Wall was merged into itself.")
            return -1
        if other.is_master:
            self.is_master = True
        for coordinate in other.sibling_cells:
            self.sibling_cells.append(coordinate)
            cell = maze_state[coordinate[0]][coordinate[1]]
            cell.wall_ref = self


def create_choice_priorities():
    """ This function will create a pseudo random prioritized list based on
    the relative probability paramaters set in the simulation. 
    """
    priority_list = []
    remaining_choices = PROBABILITIES[:]
    for _ in range(8):
        spread = sum([choice[1] for choice in remaining_choices])
        pick = random.random() * spread
        pointer = 0
        choice = remaining_choices[pointer]
        sum_choices = choice[1]
        while sum_choices < pick:
            pointer += 1
            choice = remaining_choices[pointer]
            sum_choices += choice[1]
        priority_list.append(choice[0])
        remaining_choices.pop(pointer)
    return priority_list


def maze_to_string(maze):
    """Converts a maze into a string
    Args:
        maze: The maze to convert
    Returns:
        A string representation of the maze
    """
    width = len(maze)
    height = len(maze[0])

    string = ""

    for y in range(height):
        for x in range(width):
            string += str(maze[x][y])
        string += "\n"
    
    return string


def get_window(x, y, maze_state):
    """This function will return a window cutout of the maze state centered at x, y.

    Args:
        x: The x center of the window
        y: The y center of the window
        maze_state: The state of the maze

    Returns:
        A 3*3 list cut-out of the maze_state
    """
    return [maze_state[x_slice][y-1:y+2] for x_slice in range(x-1,x+2)]


def rotate_window(window, rotation_count):
    """ Rotates a 3*3 list clockwise a specified number of times.

    Args:
        window: The 3*3 list to be rotated.
        rotation_count: The number of times to be rotated.
    """
    if rotation_count == 0:
        return window
    new_window = [[section[-i] for section in window] for i in range(1, 4)]
    return rotate_window(new_window, rotation_count - 1)


def _can_merge_edges(edges):
    """Returns True if merging the given wall pairs creates no self-merges or master-wall merges."""
    parent = {}
    master = {}

    def find(w):
        wid = w.id
        if wid not in parent:
            parent[wid] = wid
            master[wid] = w.is_master
        while parent[wid] != wid:
            parent[wid] = parent[parent[wid]]
            wid = parent[wid]
        return wid

    for w1, w2 in edges:
        r1 = find(w1)
        r2 = find(w2)
        if r1 == r2 or (master[r1] and master[r2]):
            return False
        parent[r2] = r1
        master[r1] = master[r1] or master[r2]
    return True


def can_go_forward(window):
    """ Returns True if the growing hallway can go forwards
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    if window[1][0].type == "Wall":
        return False

    edges = []
    if window[2][1].type != "Wall":
        edges.append((window[2][0].wall_ref, window[2][2].wall_ref))
    if window[0][1].type != "Wall":
        edges.append((window[0][0].wall_ref, window[0][2].wall_ref))

    return _can_merge_edges(edges)


def can_go_right(window):
    """ Returns True if the growing hallway can go right
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    if window[2][1].type == "Wall":
        return False

    if window[1][0].type != "Wall" and \
        ((window[0][0].wall_ref == window[2][0].wall_ref) or \
        (window[0][0].wall_ref.is_master + window[2][0].wall_ref.is_master == 2)):
        return False

    if window[0][1].type != "Wall" and \
        ((window[0][2].wall_ref == window[0][0].wall_ref) or \
        (window[0][2].wall_ref.is_master + window[0][0].wall_ref.is_master == 2)):
        return False

    if (window[0][1].type != "Wall" or window[1][0].type != "Wall") and (window[0][2].wall_ref == window[2][0].wall_ref or \
        window[0][2].wall_ref.is_master + window[2][0].wall_ref.is_master == 2):
        return False
    
    return True


def can_go_left(window):
    """ Returns True if the growing hallway can go left
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    if window[0][1].type == "Wall":
        return False

    if window[1][0].type != "Wall" and \
        ((window[0][0].wall_ref == window[2][0].wall_ref) or \
        (window[0][0].wall_ref.is_master + window[2][0].wall_ref.is_master == 2)):
        return False

    if window[2][1].type != "Wall" and \
        ((window[2][2].wall_ref == window[2][0].wall_ref) or \
        (window[2][2].wall_ref.is_master + window[2][0].wall_ref.is_master == 2)):
        return False

    if (window[1][0].type != "Wall" or window[2][1].type != "Wall") and (window[0][0].wall_ref == window[2][2].wall_ref or \
        window[0][0].wall_ref.is_master + window[2][2].wall_ref.is_master == 2):
        return False
    
    return True


def can_go_tee_right(window):
    """ Returns True if the growing hallway can tee right
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    if window[1][0].type == "Wall" or window[2][1].type == "Wall":
        return False

    if window[0][1].type != "Wall" and \
        ((window[0][0].wall_ref == window[0][2].wall_ref) or \
        (window[0][0].wall_ref.is_master + window[0][2].wall_ref.is_master == 2)):
        return False
    
    return True

def can_go_tee_left(window):
    """ Returns True if the growing hallway can tee left
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    if window[1][0].type == "Wall" or window[0][1].type == "Wall":
        return False

    if window[2][1].type != "Wall" and \
        ((window[2][0].wall_ref == window[2][2].wall_ref) or \
        (window[2][0].wall_ref.is_master + window[2][2].wall_ref.is_master == 2)):
        return False
    
    return True

def can_go_tee(window):
    """ Returns True if the growing hallway can tee
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    if window[0][1].type == "Wall" or window[2][1].type == "Wall":
        return False

    if window[1][0].type != "Wall" and \
        ((window[0][0].wall_ref == window[2][0].wall_ref) or \
        (window[0][0].wall_ref.is_master + window[2][0].wall_ref.is_master == 2)):
        return False
    
    return True

def can_go_cross(window):
    """ Returns True if the growing hallway can cross
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    if window[1][0].type == "Wall" or window[0][1].type == "Wall" or window[2][1].type == "Wall":
        return False
    
    return True


def can_go_dead(window):
    """ Returns True if the growing hallway can dead-end
    Args:
        window: The window of the maze.
    Returns:
        True or False if the specified action is possible.
    """

    edges = []
    if window[2][1].type != "Wall":
        edges.append((window[2][0].wall_ref, window[2][2].wall_ref))
    if window[0][1].type != "Wall":
        edges.append((window[0][0].wall_ref, window[0][2].wall_ref))
    if window[1][0].type != "Wall":
        edges.append((window[0][0].wall_ref, window[2][0].wall_ref))

    return _can_merge_edges(edges)

def get_rotation(center, edge):
    """ Returns the number of clockwise rotations needed to point the edge 'up' from the center.
    Args:
        center: The center coordinate
        edge: The edge coordinate
    Returns:
        A number between 0 and 3 (inclusive) indicating how many times the edge would need to be rotated in order to point 'up'
    """
    x_diff = edge[0] - center[0]
    y_diff = edge[1] - center[1]

    if y_diff == 1:
        return 2
    if x_diff == -1:
        return 1
    if x_diff == 1:
        return 3
    if y_diff == -1:
        return 0
    raise Exception("Unable to determine required rotation of edge")

@flag("-g", [int, int, str])
def generate(
    width,
    height,
    filename,
    should_print = True,
    animate = False,
    should_save_image = False,
    video_path = None,
    wall_width = 1,
    hall_width = 1,
    offset = 0,
    fullscreen = True,
    fps = 60,
    color_halls_by_length = False,
    length_color_scale = 1.5,
):
    """This callback function will generate a maze with a specified width and height.
    The minimum width is 3 and the minimum height is 5.
    Even dimensions will be shifted up one.
    Args:
        width: The width of the maze.
        height: The height of the maze.
        filename: Optional file path to save the text maze to.
        should_print: Whether or not the maze should be printed to console.
        animate: Whether to render live animation via Renderer.
        should_save_image: Whether to save a PNG snapshot when rendering finishes.
        video_path: Optional .webm file path (or True for an auto-named file in images2/).
        wall_width: Pixel width/height of wall cells in the renderer.
        hall_width: Pixel width/height of hallway cells in the renderer.
        offset: Pixel margin around the rendered maze.
        fullscreen: Whether the renderer window starts in fullscreen mode.
        fps: Frame rate for video recording.
        color_halls_by_length: Whether hallway brightness scales with cell path_length.
        length_color_scale: Multiplier applied to path_length when coloring hallways.
    """

    if width < 3 or height < 5:
        print("Error! Minimum maze size is 3x5!")
        return None

    width = max(3, width - ((width % 2) - 1))
    height = max(5, height - ((height % 2) - 1))

    maze_state = [[MazeCell((x, y)) for y in range(height)] for x in range(width)]
    maze_walls = [MazeWall(is_master=True), MazeWall(is_master=True)]

    maze_state[1][1].type = "Start"
    maze_state[1][1].path_length = 1
    maze_state[-2][-2].type = "End"
    maze_state[-2][-2].path_length = 1

    for i in range(width):
        maze_state[i][0].type = "Wall"
        maze_state[i][0].wall_ref = maze_walls[1]
        maze_walls[1].sibling_cells.append((i, 0))
        maze_state[i][-1].type = "Wall"
        maze_state[i][-1].wall_ref = maze_walls[0]
        maze_walls[0].sibling_cells.append((i, height - 1))

    for i in range(height - 2):
        maze_state[0][i + 1].type = "Wall"
        maze_state[0][i + 1].wall_ref = maze_walls[0]
        maze_walls[0].sibling_cells.append((0, i + 1))
        maze_state[-1][i + 1].type = "Wall"
        maze_state[-1][i + 1].wall_ref = maze_walls[1]
        maze_walls[1].sibling_cells.append((width - 1, i + 1))

    for y in range((height - 3) // 2):
        y = y * 2 + 2
        for x in range((width - 3) // 2):
            x = x * 2 + 2
            maze_walls.append(MazeWall((x, y)))
            maze_state[x][y].type = "Wall"
            maze_state[x][y].wall_ref = maze_walls[-1]

    growing_halls = [(1, 1, 3), (width - 2, height - 2, 1)]
    encased_cells = []

    resolved_video_path = f"images2/{random.randint(0,100000)}.webm" if video_path is True else video_path
    should_render = animate or bool(resolved_video_path)
    if should_render:
        renderer = render.Renderer(
            maze_state,
            wall_width=wall_width,
            hall_width=hall_width,
            offset=offset,
            fullscreen=fullscreen,
            video_path=resolved_video_path,
            fps=fps,
            color_halls_by_length=color_halls_by_length,
            length_color_scale=length_color_scale,
        )

    stepper = 0
    stepper_target = 2
    while len(growing_halls) > 0:

        if should_render and stepper == stepper_target:
            result = renderer.draw_dirty(maze_state)
            stepper = 0
            stepper_target = len(growing_halls) * 10
            if not result:
                return maze_state

        stepper += 1

        window_coordinates = growing_halls.pop(0)
        window = get_window(window_coordinates[0], window_coordinates[1], maze_state)
        window = rotate_window(window, window_coordinates[2])

        if window[1][1].type == "Hall":
            continue
        else:
            if window[1][1].type not in ["Start", "End"]:
                window[1][1].type = "Hall"

        if should_render:
            renderer.mark_window(window)

        priorities = create_choice_priorities()

        if not can_go_forward(window):
            priorities.remove("Forward")
        if not can_go_right(window):
            priorities.remove("Right")
        if not can_go_left(window):
            priorities.remove("Left")
        if not can_go_tee_right(window):
            priorities.remove("Tee Right")
        if not can_go_tee_left(window):
            priorities.remove("Tee Left")
        if not can_go_tee(window):
            priorities.remove("Tee")
        if not can_go_cross(window):
            priorities.remove("Cross")
        if not can_go_dead(window):
            priorities.remove("Dead")

        current_path_length = window[1][1].path_length

        if current_path_length < MINIMUM_PATH_LENGTH:
            if "Forward" in priorities or "Right" in priorities or "Left" in priorities:
                for choice in ["Tee Right", "Tee Left", "Tee", "Cross", "Dead"]:
                    try:
                        priorities.remove(choice)
                    except:
                        pass
        
        if len(priorities) == 0:
            encased_cells.append(window[1][1].coord)
            print("FOUND ENCASED")
            continue

        choice = priorities[0]
        continuations = []

        match choice:
            case "Forward":
                if window[0][1].type != "Wall":
                    window[0][1].type = "Wall"
                    window[0][1].wall_ref = MazeWall(window[0][1].coord)
                    window[0][0].wall_ref.merge(window[0][1].wall_ref, maze_state)
                    window[0][2].wall_ref.merge(window[0][1].wall_ref, maze_state)
                if window[2][1].type != "Wall":
                    window[2][1].type = "Wall"
                    window[2][1].wall_ref = MazeWall(window[2][1].coord)
                    window[2][0].wall_ref.merge(window[2][1].wall_ref, maze_state)
                    window[2][2].wall_ref.merge(window[2][1].wall_ref, maze_state)
                
                continuations = ["Forward"]
                window[1][0].path_length = current_path_length + 1
                window[1][0].type = "Hall"

            case "Right":
                if window[0][1].type != "Wall":
                    window[0][1].type = "Wall"
                    window[0][1].wall_ref = MazeWall(window[0][1].coord)
                    window[0][0].wall_ref.merge(window[0][1].wall_ref, maze_state)
                    window[0][2].wall_ref.merge(window[0][1].wall_ref, maze_state)
                if window[1][0].type != "Wall":
                    window[1][0].type = "Wall"
                    window[1][0].wall_ref = MazeWall(window[1][0].coord)
                    window[0][0].wall_ref.merge(window[1][0].wall_ref, maze_state)
                    window[1][0].wall_ref.merge(window[2][0].wall_ref, maze_state)
                continuations = ["Right"]
                window[2][1].path_length = current_path_length + 1
                window[2][1].type = "Hall"

            case "Left":
                if window[2][1].type != "Wall":
                    window[2][1].type = "Wall"
                    window[2][1].wall_ref = MazeWall(window[2][1].coord)
                    window[2][0].wall_ref.merge(window[2][1].wall_ref, maze_state)
                    window[2][1].wall_ref.merge(window[2][2].wall_ref, maze_state)
                if window[1][0].type != "Wall":
                    window[1][0].type = "Wall"
                    window[1][0].wall_ref = MazeWall(window[1][0].coord)
                    window[0][0].wall_ref.merge(window[1][0].wall_ref, maze_state)
                    window[1][0].wall_ref.merge(window[2][0].wall_ref, maze_state)
                continuations = ["Left"]
                window[0][1].path_length = current_path_length + 1
                window[0][1].type = "Hall"

            case "Tee Right":
                if window[0][1].type != "Wall":
                    window[0][1].type = "Wall"
                    window[0][1].wall_ref = MazeWall(window[0][1].coord)
                    window[0][0].wall_ref.merge(window[0][1].wall_ref, maze_state)
                    window[0][2].wall_ref.merge(window[0][1].wall_ref, maze_state)
                continuations = ["Right", "Forward"]
                window[1][0].path_length = 0
                window[2][1].path_length = 0
                window[1][0].type = "Hall"
                window[2][1].type = "Hall"

            case "Tee Left":
                if window[2][1].type != "Wall":
                    window[2][1].type = "Wall"
                    window[2][1].wall_ref = MazeWall(window[2][1].coord)
                    window[2][0].wall_ref.merge(window[2][1].wall_ref, maze_state)
                    window[2][1].wall_ref.merge(window[2][2].wall_ref, maze_state)
                continuations = ["Left", "Forward"]
                window[1][0].path_length = 0
                window[0][1].path_length = 0
                window[1][0].type = "Hall"
                window[0][1].type = "Hall"

            case "Tee":
                if window[1][0].type != "Wall":
                    window[1][0].type = "Wall"
                    window[1][0].wall_ref = MazeWall(window[1][0].coord)
                    window[0][0].wall_ref.merge(window[1][0].wall_ref, maze_state)
                    window[1][0].wall_ref.merge(window[2][0].wall_ref, maze_state)
                continuations = ["Left", "Right"]
                window[0][1].path_length = 0
                window[2][1].path_length = 0
                window[0][1].type = "Hall"
                window[2][1].type = "Hall"

            case "Cross":
                continuations = ["Right", "Left", "Forward"]
                window[1][0].path_length = 0
                window[0][1].path_length = 0
                window[2][1].path_length = 0
                window[1][0].type = "Hall"
                window[0][1].type = "Hall"
                window[2][1].type = "Hall"

            case "Dead":
                if window[2][1].type != "Wall":
                    window[2][1].type = "Wall"
                    window[2][1].wall_ref = MazeWall(window[2][1].coord)
                    window[2][0].wall_ref.merge(window[2][1].wall_ref, maze_state)
                    window[2][1].wall_ref.merge(window[2][2].wall_ref, maze_state)

                if window[0][1].type != "Wall":
                    window[0][1].type = "Wall"
                    window[0][1].wall_ref = MazeWall(window[0][1].coord)
                    window[0][0].wall_ref.merge(window[0][1].wall_ref, maze_state)
                    window[0][1].wall_ref.merge(window[0][2].wall_ref, maze_state)

                if window[1][0].type != "Wall":
                    window[1][0].type = "Wall"
                    window[1][0].wall_ref = MazeWall(window[1][0].coord)
                    window[0][0].wall_ref.merge(window[1][0].wall_ref, maze_state)
                    window[1][0].wall_ref.merge(window[2][0].wall_ref, maze_state)

            case _:
                raise Exception("No matching choices were found.")

        for continuation in continuations:
            match continuation:
                case "Forward":
                    next_path_length = window[1][0].path_length + 1
                    next_x = window[1][0].coord[0] - (window[1][1].coord[0] - window[1][0].coord[0])
                    next_y = window[1][0].coord[1] - (window[1][1].coord[1] - window[1][0].coord[1])
                    maze_state[next_x][next_y].path_length = next_path_length
                    rotation = get_rotation(window[1][1].coord, window[1][0].coord)
                    growing_halls.append((next_x, next_y, rotation))
                case "Right":
                    next_path_length = window[2][1].path_length + 1
                    next_x = window[2][1].coord[0] - (window[1][1].coord[0] - window[2][1].coord[0])
                    next_y = window[2][1].coord[1] - (window[1][1].coord[1] - window[2][1].coord[1])
                    maze_state[next_x][next_y].path_length = next_path_length
                    rotation = get_rotation(window[1][1].coord, window[2][1].coord)
                    growing_halls.append((next_x, next_y, rotation))
                case "Left":
                    next_path_length = window[0][1].path_length + 1
                    next_x = window[0][1].coord[0] - (window[1][1].coord[0] - window[0][1].coord[0])
                    next_y = window[0][1].coord[1] - (window[1][1].coord[1] - window[0][1].coord[1])
                    maze_state[next_x][next_y].path_length = next_path_length
                    rotation = get_rotation(window[1][1].coord, window[0][1].coord)
                    growing_halls.append((next_x, next_y, rotation))
                case _:
                    raise Exception("No matching continuation was found.")

    if ALLOW_ORPHANS == False:
        orphans = [
            (x * 2 + 2, y * 2 + 2)
            for x in range((len(maze_state) - 3) // 2)
            for y in range((len(maze_state[0]) - 3) // 2)
            if not maze_state[x * 2 + 2][y * 2 + 2].wall_ref.is_master
        ]

        while orphans:
            next_orphans = []
            made_progress = False
            for x, y in orphans:
                cell = maze_state[x][y]
                if cell.wall_ref.is_master:
                    continue
                options = [
                    (maze_state[x + 1][y], maze_state[x + 2][y]),
                    (maze_state[x - 1][y], maze_state[x - 2][y]),
                    (maze_state[x][y + 1], maze_state[x][y + 2]),
                    (maze_state[x][y - 1], maze_state[x][y - 2]),
                ]
                options = [option for option in options if option[1].wall_ref.is_master]
                if not options:
                    next_orphans.append((x, y))
                    continue

                connector = random.choice(options)
                connector[0].type = "Wall"
                if should_render:
                    renderer.mark_cell(*connector[0].coord)
                if connector[0].wall_ref is None:
                    connector[0].wall_ref = MazeWall(connector[0].coord)
                connector[0].wall_ref.merge(connector[1].wall_ref, maze_state)
                cell.wall_ref.merge(connector[0].wall_ref, maze_state)
                made_progress = True

            if not made_progress:
                break
            orphans = next_orphans

    if should_render:
        renderer.draw_dirty(maze_state)
        renderer.stop_recording()

    if should_save_image and should_render:
        renderer.save_image(f"images2/{random.randint(0,100000)}.png")

    if should_print:    
        print(maze_to_string(maze_state))
    if filename:
        with open(filename, 'w') as file:
            file.write(maze_to_string(maze_state))
    return maze_state
    

def load_maze(filepath):
    """ Given a path to a maze file, it will convert the file into a basic maze.
    Args:
        filepath: The path to the maze file
    Returns:
        A nested list representing the state of the maze file
    """

    string_rows = []
    with open(filepath, 'r') as file:
        for row in file:
            string_rows.append(row.strip("\n"))
    
    rows = len(string_rows)
    columns = len(string_rows[0])

    maze_state = [[MazeCell((x, y)) for y in range(rows)] for x in range(columns)]

    for column in maze_state:
        for cell in column:
            x, y = cell.coord
            match string_rows[y][x]:
                case "#":
                    cell.type = "Wall"
                case " ":
                    cell.type = "Hall"
                case "S":
                    cell.type = "Start"
                case "E":
                    cell.type = "End"
                case _:
                    raise Exception(f"Unknown maze_cell type '{string_rows[y][x]}'")
    
    return maze_state

@flag('-s', [str])
def solve(filepath):
    """ Given a path to a maze-file, it will attempt to find a valid solution to the maze file, printing the solution to the console.
    Args:
        filepath: The path to the maze file
    Returns:
        The solved maze (inapplicable for console use)
    """

    maze_state = load_maze(filepath)
    if trace_solution(maze_state):
        print("Success! The path is as follows:")
        print(maze_to_string(maze_state), end ="")
    else:
        print("Error! Solver could find no solution to maze!")

def trace_solution(maze, caller = (0, 1), feeler = (1, 1)):
    """ Given a maze, this function will trace a valid solution through the maze using a recursive backtrace algorithm.
    Args:
        maze: The maze to solve
    """
    feeler_cell = maze[feeler[0]][feeler[1]]
    caller_cell = maze[caller[0]][caller[1]]

    if feeler_cell.type == "End":
        caller_cell.type = "Trace"
        return True

    rotation = get_rotation(caller, feeler)
    window = get_window(feeler[0], feeler[1], maze)
    window = rotate_window(window, rotation)

    continuations = []
    if window[0][1].type == "Hall" or window[0][1].type == "End":
        continuations.append("Left")
    if window[1][0].type == "Hall" or window[1][0].type == "End":
        continuations.append("Forward")
    if window[2][1].type == "Hall" or window[2][1].type == "End":
        continuations.append("Right")

    try:
        for continuation in continuations:
            match continuation:
                case "Forward":
                    trace = trace_solution(maze, feeler, (window[1][0].coord[0], window[1][0].coord[1]))
                    if trace:
                        feeler_cell.type = "Trace" if feeler_cell.type != "Start" else "Start"
                        if caller == (0, 1) or caller_cell.type == "Start":
                            pass
                        else:
                            caller_cell.type = "Trace"
                        return True
                case "Right":
                    trace = trace_solution(maze, feeler, (window[2][1].coord[0], window[2][1].coord[1]))
                    if trace:
                        feeler_cell.type = "Trace" if feeler_cell.type != "Start" else "Start"
                        if caller == (0, 1) or caller_cell.type == "Start":
                            pass
                        else:
                            caller_cell.type = "Trace"
                        return True
                case "Left":
                    trace = trace_solution(maze, feeler, (window[0][1].coord[0], window[0][1].coord[1]))
                    if trace:
                        feeler_cell.type = "Trace" if feeler_cell.type != "Start" else "Start"
                        if caller == (0, 1) or caller_cell.type == "Start":
                            pass
                        else:
                            caller_cell.type = "Trace"
                        return True
    except RecursionError:
        print("Error! Maze too large! Maximum recursion depth exceeded!")
        return False

    return False


if __name__ == "__main__":

    maze = generate(1920*2, 1080*2, None, False, True, True, video_path=f"{random.randint(0, 1000)}recording.webm")
    pygame.quit()
    process_flags()